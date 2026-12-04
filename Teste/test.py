#!/usr/bin/env python3
"""Roda um executável do CSP várias vezes por instância e imprime a média
de fitness e tempo. Aceita uma instância, várias, pastas inteiras ou uma
lista de nomes (mesmo formato da entrada do test.cpp).

Exemplos:
    python3 Teste/test.py ils/ils-1/ils instancias/csp_rnd_tar/2-10-1000-1-0.csp
    python3 Teste/test.py ils/ils-1/ils instancias/csp_rnd_tar -n 3
    python3 Teste/test.py sa/sa-1/sa -l input.txt -d instancias/csp_rnd_tar
"""

import argparse
import re
import statistics
import subprocess
import sys
import time
from pathlib import Path
import random

CASAS = 7
RE_FITNESS = re.compile(r"fitness\s*=\s*(-?\d+)")
RE_SECONDS = re.compile(r"seconds\s*=\s*([0-9.eE+-]+)")


def coleta_instancias(args):
    """Monta a lista de instâncias a partir dos posicionais e da --lista."""
    instancias = []
    for caminho in args.instancias:
        p = Path(caminho)
        if p.is_dir():
            if args.sample:
                instancias.extend(random.choices(sorted(p.glob("*.csp")), k = args.sample))
            else:
                instancias.extend(sorted(p.glob("*.csp")))
        else:
            instancias.append(p)

    if args.lista:
        base = Path(args.pasta) if args.pasta else Path(".")
        with open(args.lista, encoding="utf-8") as f:
            for linha in f:
                nome = linha.strip()
                if nome:
                    instancias.append(base / nome)

    faltando = [str(p) for p in instancias if not p.is_file()]
    if faltando:
        sys.exit("instância(s) não encontrada(s):\n  " + "\n  ".join(faltando))
    if not instancias:
        sys.exit("nenhuma instância informada")
    return instancias


def executa(exe, instancia, threads = 8):
    """Executa uma vez e devolve (fitness, segundos, tempo_medido_pelo_script)."""
    inicio = time.perf_counter()
    r = subprocess.run([exe, str(instancia), str(threads)], capture_output=True, text=True)
    parede = time.perf_counter() - inicio

    if r.stderr:
        sys.stderr.write(r.stderr)
    if r.returncode != 0:
        raise RuntimeError(f"código de saída {r.returncode}")

    m_fit = RE_FITNESS.search(r.stdout)
    if not m_fit:
        raise RuntimeError("saída sem 'fitness = ...'")
    m_sec = RE_SECONDS.search(r.stdout)
    if m_sec:
        return int(m_fit.group(1)), float(m_sec.group(1)), False
    return int(m_fit.group(1)), parede, True


def main():
    parser = argparse.ArgumentParser(
        description="Média de fitness e tempo de um algoritmo do CSP sobre uma ou mais instâncias.")
    parser.add_argument("executavel", help="caminho do executável (ex.: ils/ils-1/ils)")
    parser.add_argument("instancias", nargs="*",
                        help="arquivos .csp e/ou pastas (pasta = todos os .csp dela)")
    parser.add_argument("-n", "--execucoes", type=int, default=5,
                        help="execuções por instância (padrão: 5)")
    parser.add_argument("-l", "--lista",
                        help="arquivo com um nome de instância por linha")
    parser.add_argument("-d", "--pasta",
                        help="pasta base para os nomes da --lista (ex.: instancias/csp_rnd_tar)")
    parser.add_argument("-s", "--sample", type=int,
                        help="número de instâncias aleatórias a serem seleciondas")
    parser.add_argument("-t", "--threads", type=int, default=8, help="número de threads")
    args = parser.parse_args()

    if args.execucoes < 1:
        sys.exit("--execucoes deve ser >= 1")

    if args.threads < 1:
        sys.exit("--threads deve ser >= 1")

    exe = args.executavel
    # caminho relativo sem barra seria procurado no PATH
    if "/" not in exe and Path(exe).is_file():
        exe = "./" + exe

    instancias = coleta_instancias(args)

    medias_fit, medias_sec = [], []
    erros = 0

    for inst in instancias:
        fits, secs = [], []
        medido_pelo_script = False
        try:
            for _ in range(args.execucoes):
                fit, sec, parede = executa(exe, inst, args.threads)
                fits.append(fit)
                secs.append(sec)
                medido_pelo_script |= parede
        except (RuntimeError, OSError) as e:
            print(f"instância = {inst.name}\nERRO: {e}\n", flush=True)
            erros += 1
            continue

        mf, ms, stdf = statistics.mean(fits), statistics.mean(secs), statistics.stdev(fits)
        cv = stdf / mf * 100.0

        medias_fit.append(mf)
        medias_sec.append(ms)

        obs = " (tempo medido pelo script)" if medido_pelo_script else ""
        print(f"instância = {inst.name}")
        print(f"fitness = {mf:.{CASAS}f}   (min {min(fits)}, max {max(fits)})")
        print(f"fitness standard deviation = {stdf:.{CASAS}f}")
        print(f"coeficiente de variação = {cv:.{CASAS}f} %")
        print(f"seconds = {ms:.{CASAS}f}{obs}")
        print(flush=True)

    if len(instancias) > 1 and medias_fit:
        print(f"--- resumo: {len(medias_fit)} instância(s), {args.execucoes} execução(ões) cada ---")
        print(f"fitness médio = {statistics.mean(medias_fit):.{CASAS}f}")
        print(f"seconds médio = {statistics.mean(medias_sec):.{CASAS}f}")
        print(f"seconds total = {sum(medias_sec) * args.execucoes:.{CASAS}f}")

    if erros:
        print(f"{erros} instância(s) com erro", file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()
