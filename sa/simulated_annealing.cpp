#include "simulated_annealing.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <cerrno>
#include <cstring>
#include <cstdlib>

namespace csp
{

Config::Config(const char *filename)
    : gen(std::chrono::steady_clock::now().time_since_epoch().count())
    , p(0, 1)
{
	load(filename);
}

Config::~Config()
{

}

void Config::load(const char *filename)
{
    std::fstream fs(filename, std::ios_base::in);
	
	if(!fs.is_open())
    {
		std::cout << "o arquivo " << filename << "não foi aberto: " << std::strerror(errno) << "\n";
		std::exit(EXIT_FAILURE);
	}
    else if(!(fs >> a >> n >> m) || a <= 0 || n <= 0 || m <= 0)
    {
        std::cerr << "cabecalho (a n m) ausente ou nao positivo\n";
        std::exit(EXIT_FAILURE);
    }

    std::vector<std::string> word(n);

	alpha.resize(a);
	word_t.resize(m);
    dist.assign(n, 0);
    solucao.resize(m);

	for(int i = 0; i < a; ++i) fs >> alpha[i];
	for(int i = 0; i < n; ++i) fs >> word[i];

    for(int j = 0; j < m; ++j)
    {
        word_t[j].resize(n);
        for(int i = 0; i < n; ++i)
            word_t[j][i] = word[i][j];
    }

    mutaveis.clear();

    for(int j = 0; j < m; ++j)
    {
        const auto& col = word_t[j];
        const char ch = col.front();

        if(std::any_of(col.begin() + 1, col.end(), [ch](char c) { return c != ch; }))
            mutaveis.push_back(j);
    }

    rnd_pos = std::uniform_int_distribution<int>(0, static_cast<int>(mutaveis.size()) - 1);
    rnd_word = std::uniform_int_distribution<int>(0, n - 1);
	
	fs.close();	
}

SimulatedAnnealing::SimulatedAnnealing(std::unique_ptr<Config> cfg)
    : _config(std::move(cfg))
{

}

void SimulatedAnnealing::run()
{
    const auto starting = std::chrono::steady_clock::now();

    const int n = _config->n;
    const int m = _config->m;
    auto& dist = _config->dist;
    auto& word_t = _config->word_t;
    auto& solucao = _config->solucao;
    auto& rnd_pos = _config->rnd_pos;
    auto& rnd_word = _config->rnd_word;
    auto& p = _config->p;
    auto& gen = _config->gen;
    const auto& mutaveis = _config->mutaveis;
    
	int fitness {};
	double T = TMAX;
	
	_config->initial_solution(solucao, _config->gen);

    std::string candidato = solucao;

	for(int i = 0; i < n; ++i) 
    {
		for(int j = 0; j < m; ++j)
            dist[i] += word_t[j][i] != candidato[j];

		fitness = std::max(fitness, dist[i]);
	}
	
	int bestfit = fitness;
	
	while(T > zero)
    {
        const double THRESHOLD = exp(-1.0 / T);

		for(int i = 0; i < m; ++i)
        {
            const int pos = mutaveis[rnd_pos(gen)];
            const int idx = rnd_word(gen);

			int fit {};
			const char from = candidato[pos], to = word_t[pos][idx];

            if(from == to)
                continue;
			
			for(int i = 0; i < n; ++i)
				fit = std::max(fit, dist[i] + (word_t[pos][i] == from) - (word_t[pos][i] == to));
			
			const int delta = fit - fitness;
				
			if(delta <= 0 || p(gen) < THRESHOLD)
            {
				candidato[pos] = to;
				fitness = fit;

				if(fit < bestfit)
                {
					bestfit = fit;
					std::copy(candidato.begin(), candidato.end(), solucao.begin());
				}

				for(int i = 0; i < n; ++i)
					dist[i] += (word_t[pos][i] == from) - (word_t[pos][i] == to);
			}
		}

		T *= red;
	}
	
	const auto ending = std::chrono::steady_clock::now();

    report(bestfit, solucao, std::chrono::duration<double>(ending - starting).count());
}

void SimulatedAnnealing::report(int fitness, std::string& solucao, double seconds)
{
    std::cout << "fitness = " << fitness << '\n';

	std::cout.precision(7);
	std::cout.setf(std::ios_base :: fixed);
	std::cout << "seconds = " << seconds << '\n';

	if(check(solucao) != fitness)
		std::cerr << "FITNESS INCONSISTENTE\n";
}

int SimulatedAnnealing::check(std::string& s)
{
	const int n = _config->n;
	const int m = _config->m;
    const auto& word_t = _config->word_t;

    int best {};

    for(int i = 0; i < n; ++i)
	{
        int d {};

        for (int j = 0; j < m; ++j)
            d += word_t[j][i] != s[j];

        best = std::max(best, d);
    }

    return best;
}

}