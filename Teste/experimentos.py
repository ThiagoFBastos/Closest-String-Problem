#!/usr/bin/env python3
"""Roda as variantes de um algoritmo nas instâncias do README.md e imprime as
tabelas de respostas (fitness, lb, ub, ER% e desvio padrão) e de tempo.

Exemplos:
    python3 Teste/experimentos.py sa
    python3 Teste/experimentos.py ils -g mcclure hufsky --csv ils.csv
    python3 Teste/experimentos.py sa sap ga -g chimani -i 2-10-500-3-5 -n 5
"""

import argparse
import csv
import statistics
import subprocess
import sys
from pathlib import Path

from test import executa

RAIZ = Path(__file__).resolve().parent.parent
INSTANCIAS = RAIZ / "instancias"

# nome: (título, executável, tabelas); cada tabela é o conjunto de variantes
# comparadas entre si no ER% e no desvio padrão
ALGORITMOS = {
    "sa": ("SA", "sa/sa-{v}/sa", [[1, 2, 3, 4], [5, 6, 7, 8]]),
    "sap": ("SA paralelo", "sa/sa-{v}/sap-{v}/sa", [[1, 2, 3, 4], [5, 6, 7, 8]]),
    "ils": ("ILS", "ils/ils-{v}/ils", [[1, 2, 3, 4], [5, 6, 7, 8]]),
    "ilsp": ("ILS paralelo", "ils/ils-{v}/parallel/ils", [[1, 2, 3, 4], [5, 6, 7, 8]]),
    "ga": ("GA", "ga/ga", [[None]]),
}

# nome: (pasta das instâncias, arquivo com lb e ub, instâncias das tabelas 4.1 a 4.3)
GRUPOS = {
    "mcclure": ("mcclure_tar", "results_mcclure.csv", """
        McClure-582-20-10-141 McClure-582-20-12-141 McClure-582-20-6-141
        McClure-586-20-10-98 McClure-586-20-12-98 McClure-586-20-6-100
    """.split()),
    "hufsky": ("hufsky_tar", "results_hufsky.csv", """
        Hufsky-30-250-0 Hufsky-50-250-12 Hufsky-40-250-25 Hufsky-40-300-1
        Hufsky-30-300-16 Hufsky-30-300-35 Hufsky-30-350-28 Hufsky-40-350-4
        Hufsky-50-350-33 Hufsky-50-400-2 Hufsky-30-400-24 Hufsky-20-400-19
        Hufsky-40-450-7 Hufsky-20-450-3 Hufsky-30-450-4 Hufsky-30-500-25
        Hufsky-50-500-12 Hufsky-40-500-20
    """.split()),
    "chimani": ("csp_rnd_tar", "results_csp_rnd.csv", """
        20-50-250-3-5 2-50-250-5-7 2-30-250-2-5 2-50-500-5-8 2-10-500-3-5
        4-20-500-1-5 2-30-750-4-5 4-10-750-2-8 20-30-750-3-0 20-50-1000-4-9
        4-50-1000-4-4 4-20-1000-2-4 4-40-2000-2-2 4-40-2000-5-0 4-40-2000-5-1
        2-50-5000-4-5 2-30-5000-2-5 20-40-5000-5-6 4-20-10000-2-6
        2-40-10000-3-2 20-30-10000-4-8
    """.split()),
}

CABECALHO_CSV = ["algoritmo", "grupo", "instancia", "variante", "execucoes", "fitness",
                 "fitness_min", "fitness_max", "segundos", "lb", "ub", "er_pct", "sigma"]


def coluna(alg, v):
    """Nome da coluna de uma variante, como no README: sa1, ils5, ga..."""
    return alg if v is None else f"{alg}{v}"


def caminho_exe(alg, v):
    return RAIZ / ALGORITMOS[alg][1].format(v=v)


def seleciona_tabelas(algoritmos, variantes):
    """Lista de (algoritmo, variantes da tabela), já filtrada pela --variantes."""
    tabelas = []
    for alg in algoritmos:
        grupos = ALGORITMOS[alg][2]
        if variantes and alg != "ga":
            existentes = [v for g in grupos for v in g]
            invalidas = [str(v) for v in variantes if v not in existentes]
            if invalidas:
                sys.exit(f"{alg} não tem a(s) variante(s): {', '.join(invalidas)}")
            grupos = [[v for v in g if v in variantes] for g in grupos]
        tabelas.extend((alg, g) for g in grupos if g)
    return tabelas


def seleciona_instancias(grupos, nomes):
    """Dicionário grupo -> [(caminho, lb, ub)], já filtrado pela --instancias."""
    pedidas = {n.removesuffix(".csp") for n in nomes or []}
    desconhecidas = pedidas - {i for g in grupos for i in GRUPOS[g][2]}
    if desconhecidas:
        sys.exit(f"instância(s) fora das tabelas do README ({', '.join(grupos)}): "
                 + ", ".join(sorted(desconhecidas)))

    selecao = {}
    for grupo in grupos:
        pasta, arquivo, instancias = GRUPOS[grupo]
        with open(INSTANCIAS / arquivo, encoding="utf-8", newline="") as f:
            limites = {l["filename"]: (int(l["lb"]), int(l["ub"]))
                       for l in csv.DictReader(f, delimiter=";")
                       if l["filename"].removesuffix(".csp") in instancias}
        escolhidas = [f"{i}.csp" for i in instancias if not pedidas or i in pedidas]
        if escolhidas:
            selecao[grupo] = [(INSTANCIAS / pasta / nome, *limites[nome]) for nome in escolhidas]
    return selecao


def compila(executaveis):
    for exe in executaveis:
        print(f"compilando {exe.parent.relative_to(RAIZ)}", file=sys.stderr, flush=True)
        try:
            r = subprocess.run(["make", "-C", str(exe.parent)], capture_output=True, text=True)
        except FileNotFoundError:
            sys.exit("make não encontrado: rode o script no Linux ou no WSL")
        if r.returncode != 0:
            sys.exit(f"{r.stdout}{r.stderr}erro ao compilar {exe.parent.relative_to(RAIZ)}")


def roda_variante(exe, instancia, args):
    """Devolve ([fitness], [segundos]) das execuções ou None se alguma falhar."""
    fits, secs = [], []
    try:
        for _ in range(args.execucoes):
            fit, sec, _ = executa(str(exe), instancia, args.threads)
            fits.append(fit)
            secs.append(sec)
    except (RuntimeError, OSError) as e:
        print(f"ERRO: {exe.relative_to(RAIZ)} em {instancia.name}: {e}", file=sys.stderr)
        return None
    return fits, secs


def calcula(medias, lb):
    """Erro relativo (%) da melhor média em relação ao lb e desvio padrão
    populacional entre as médias das variantes, como nas tabelas do README.
    Com uma variante só não há desvio (None)."""
    sigma = statistics.pstdev(medias) if len(medias) > 1 else None
    return (min(medias) - lb) / lb * 100.0, sigma


def imprime_tabela(titulo, cabecalho, linhas):
    larguras = [max(len(l[i]) for l in [cabecalho, *linhas]) for i in range(len(cabecalho))]
    print(titulo)
    for linha in [cabecalho, *linhas]:
        print("  ".join(c.ljust(w) if i == 0 else c.rjust(w)
                        for i, (c, w) in enumerate(zip(linha, larguras))))
    print(flush=True)


def roda_tabela(alg, variantes, grupo, instancias, args, saida_csv):
    """Roda um grupo de instâncias, imprime as tabelas e devolve o número de erros."""
    colunas = [coluna(alg, v) for v in variantes]
    respostas, tempos = [], []
    erros = 0

    for k, (instancia, lb, ub) in enumerate(instancias, 1):
        print(f"[{alg} {grupo} {k}/{len(instancias)}] {instancia.name}", file=sys.stderr, flush=True)

        resultados = [roda_variante(caminho_exe(alg, v), instancia, args) for v in variantes]
        falhas = resultados.count(None)
        erros += falhas

        medias = [r and statistics.mean(r[0]) for r in resultados]
        segundos = [r and statistics.mean(r[1]) for r in resultados]

        # com alguma variante faltando, ER% e desvio não seriam comparáveis
        er, sigma = (None, None) if falhas else calcula(medias, lb)

        nome = ("*" if er == 0 else "") + instancia.name
        fit_txt = ["ERRO" if x is None else f"{x:.3f}" for x in medias]
        sec_txt = ["ERRO" if x is None else f"{x:.7f}" for x in segundos]
        er_txt, sigma_txt = ("-" if x is None else f"{x:.3f}" for x in (er, sigma))
        limites = [f"{lb:.3f}", f"{ub:.3f}"]

        if len(variantes) == 1:
            respostas.append([nome, *fit_txt, *sec_txt, *limites, er_txt])
        else:
            respostas.append([nome, *fit_txt, *limites, er_txt, sigma_txt])
            tempos.append([instancia.name, *sec_txt])

        if saida_csv:
            escritor = csv.writer(saida_csv, delimiter=";")
            for col, r, media, seg in zip(colunas, resultados, medias, segundos):
                escritor.writerow([alg, grupo, instancia.name, col, args.execucoes, media,
                                   r and min(r[0]), r and max(r[0]), seg, lb, ub, er, sigma])
            saida_csv.flush()

    titulo = f"{ALGORITMOS[alg][0]} - {grupo.capitalize()}"
    if len(variantes) == 1:
        # uma variante só: não há desvio entre variantes e o tempo cabe na mesma tabela
        imprime_tabela(f"{titulo} - Respostas e tempo (s)",
                       ["instância", *colunas, "t", "lb", "ub", "ER%"], respostas)
    else:
        imprime_tabela(f"{titulo} - Respostas",
                       ["instância", *colunas, "lb", "ub", "ER%", "σ"], respostas)
        imprime_tabela(f"{titulo} - Tempo de execução (s)", ["instância", *colunas], tempos)
    return erros


def main():
    parser = argparse.ArgumentParser(
        description="Roda as variantes de um algoritmo nas instâncias do README e calcula "
                    "fitness, erro relativo, desvio padrão e tempo.")
    parser.add_argument("algoritmos", nargs="+", choices=ALGORITMOS,
                        help="sa, sap (SA paralelo), ils, ilsp (ILS paralelo) e/ou ga")
    parser.add_argument("-g", "--grupos", nargs="+", choices=GRUPOS, default=list(GRUPOS),
                        help="grupos de instâncias (padrão: todos)")
    parser.add_argument("-i", "--instancias", nargs="+", metavar="NOME",
                        help="roda só estas instâncias das tabelas do README")
    parser.add_argument("-v", "--variantes", nargs="+", type=int, metavar="N",
                        help="roda só estas variantes (padrão: todas; não se aplica ao ga)")
    parser.add_argument("-n", "--execucoes", type=int, default=3,
                        help="execuções por instância e variante (padrão: 3)")
    parser.add_argument("-t", "--threads", type=int, default=8,
                        help="threads das versões paralelas (padrão: 8)")
    parser.add_argument("--csv", metavar="ARQUIVO",
                        help="grava também os resultados neste arquivo, que não pode existir")
    parser.add_argument("--sem-make", action="store_true",
                        help="não compila antes de rodar")
    args = parser.parse_args()

    if args.execucoes < 1:
        sys.exit("--execucoes deve ser >= 1")
    if args.threads < 1:
        sys.exit("--threads deve ser >= 1")

    tabelas = seleciona_tabelas(args.algoritmos, args.variantes)
    selecao = seleciona_instancias(args.grupos, args.instancias)
    executaveis = [caminho_exe(alg, v) for alg, variantes in tabelas for v in variantes]

    if not args.sem_make:
        compila(executaveis)
    faltando = [str(e.relative_to(RAIZ)) for e in executaveis if not e.is_file()]
    if faltando:
        sys.exit("executável(is) não encontrado(s):\n  " + "\n  ".join(faltando))

    saida_csv = None
    if args.csv:
        try:
            saida_csv = open(args.csv, "x", encoding="utf-8", newline="")
        except OSError as e:
            sys.exit(f"não foi possível criar {args.csv}: {e.strerror}")
        csv.writer(saida_csv, delimiter=";").writerow(CABECALHO_CSV)

    erros = 0
    for alg, variantes in tabelas:
        for grupo, instancias in selecao.items():
            erros += roda_tabela(alg, variantes, grupo, instancias, args, saida_csv)

    if saida_csv:
        saida_csv.close()
    if erros:
        sys.exit(f"{erros} caso(s) com erro")


if __name__ == "__main__":
    main()
