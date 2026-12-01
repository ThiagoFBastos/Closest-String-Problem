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
