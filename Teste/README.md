# Instruções

- Não inclua espaços desnecessários na entrada
- Não inclua linhas em branco na entrada
- Coloque o executável ./test na pasta principal
- Não tenha um arquivo chamanho output.txt na mesma pasta que ./test
- Defina a macro DEBUG no código do algoritmo de Closest String Problem antes de compilar

## Exemplo

**Lembrando que os códigos foram executados em uma máquina linux**

1. Se o executável é: ./sa/sa-1/sa
2. Se a pasta com as instâncias é: instancias/csp_rnd_tar
3. Se o arquivo com o nome das instâncias é: input.txt
4. então execute: ./test ./sa/sa-1/sa csp_rnd_tar < input.txt

# Script em Python (`test.py`)

Alternativa ao `./test`: não precisa compilar nem de `output.txt`, e por padrão faz a média de **5 execuções** por instância.
Execute a partir da pasta principal (no WSL/Linux):

```
python3 Teste/test.py <executavel> <instancia-ou-pasta> [...] [-n 5] [-l lista.txt] [-d pasta-base]
```

- Uma instância: `python3 Teste/test.py ils/ils-1/ils instancias/csp_rnd_tar/2-10-1000-1-0.csp`
- Pasta inteira (todos os `.csp`): `python3 Teste/test.py ils/ils-1/ils instancias/csp_rnd_tar -n 3`
- Lista de nomes (mesmo formato do `input.txt` acima): `python3 Teste/test.py sa/sa-1/sa -l input.txt -d instancias/csp_rnd_tar`

Se o programa não imprimir `seconds = ...` (SA/GA compilados sem `DEBUG`), o script usa o tempo medido por ele mesmo e avisa na saída.

# Tabelas do README (`experimentos.py`)

Compila e roda todas as variantes de um algoritmo nas 45 instâncias das tabelas do README principal e imprime as tabelas de respostas e de tempo no mesmo formato (no WSL/Linux):

```
python3 Teste/experimentos.py <sa|sap|ils|ilsp|ga> [...] [-g mcclure hufsky chimani] [-i instancia ...] [-v 1 2 ...] [-n 3] [-t 8] [--csv arquivo] [--sem-make]
```

- `sap` e `ilsp` são as versões paralelas do SA e do ILS.
- Só um grupo: `python3 Teste/experimentos.py ils -g mcclure`
- Só algumas instâncias e variantes: `python3 Teste/experimentos.py sa -i 2-10-500-3-5 -v 1 2`
- Com `--csv`, cada instância é gravada assim que termina, útil em rodadas longas. O arquivo não pode existir antes.

Significado dos campos:

- valor de cada variante: média do fitness nas `-n` execuções (padrão: 3);
- `ER%`: (melhor média entre as variantes − `lb`) / `lb` · 100;
- `σ`: desvio padrão populacional entre as médias das variantes;
- `*`: a melhor média é igual ao `lb`.

No SA e no ILS, as variantes 1 a 4 e 5 a 8 saem em tabelas separadas, cada uma com seu `ER%` e `σ`, porque usam critérios diferentes: a maior distância nas primeiras e o máximo suave nas demais.

O `lb` e o `ub` são lidos de `instancias/results_*.csv`. Eles diferem das tabelas do README principal em duas instâncias: McClure-586-20-12-98 (77/77 em vez de 76/76) e McClure-586-20-6-100 (72/72 em vez de 72/77).
