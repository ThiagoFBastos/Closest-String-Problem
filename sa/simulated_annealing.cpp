#include "simulated_annealing.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <cerrno>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <limits>
#include <mutex>
#include <thread>

namespace csp
{

// caixa de entrada de uma thread: a anterior no anel escreve, a dona le e esvazia
struct Caixa
{
    std::mutex mtx;
    int fitness = std::numeric_limits<int>::max(); // fitness == INT_MAX => vazia
    std::string s;
    std::vector<int> dist;
};

struct Anel
{
    int num_threads;
    std::unique_ptr<Caixa[]> caixas;

    Anel(const Config &cfg, int num_threads)
        : num_threads(num_threads)
        , caixas(new Caixa[num_threads])
    {
        for(int i = 0; i < num_threads; ++i)
        {
            caixas[i].s.resize(cfg.m);
            caixas[i].dist.resize(cfg.n);
        }
    }
};

struct Workspace
{
    std::string solucao, candidato;
    std::vector<int> dist;

    std::mt19937 gen;
    std::uniform_real_distribution<double> p;
    std::uniform_int_distribution<int> rnd_pos, rnd_word;

    Anel *anel = nullptr; // nullptr => busca serial, sem trocas
    int id = 0;
    int fitness = std::numeric_limits<int>::max(); // resultado da busca

    Workspace(const Config &cfg, const std::mt19937 &gen)
        : solucao(cfg.m, '\0')
        , candidato(cfg.m, '\0')
        , dist(cfg.n, 0)
        , gen(gen)
        , p(cfg.p)
        , rnd_pos(cfg.rnd_pos)
        , rnd_word(cfg.rnd_word)
    {

    }
};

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
		std::cerr << "o arquivo " << filename << "não foi aberto: " << std::strerror(errno) << "\n";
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

    // copia o gerador do Config: mesma sequencia aleatoria da versao sem Workspace
    Workspace ws(*_config, _config->gen);

    _config->initial_solution(ws.solucao, ws.gen);

    const int fitness = anneal(ws);

    const auto ending = std::chrono::steady_clock::now();

    report(fitness, ws.solucao, std::chrono::duration<double>(ending - starting).count());
}

void SimulatedAnnealing::run_parallel(int num_threads)
{
    const auto starting = std::chrono::steady_clock::now();

    Anel anel(*_config, num_threads);
    std::vector<std::unique_ptr<Workspace>> ws(num_threads);

    // sementes e solucoes iniciais geradas na thread principal: initial_solution nao e thread-safe
    for(int i = 0; i < num_threads; ++i)
    {
        ws[i] = std::make_unique<Workspace>(*_config, std::mt19937(_config->gen()));
        ws[i]->anel = &anel;
        ws[i]->id = i;
        _config->initial_solution(ws[i]->solucao, ws[i]->gen);
    }

    std::vector<std::thread> threads;
    threads.reserve(num_threads);

    for(int i = 0; i < num_threads; ++i)
        threads.emplace_back([this, &w = *ws[i]] { anneal(w); });

    for(auto &t : threads) t.join();

    int best = 0;
    for(int i = 1; i < num_threads; ++i)
        if(ws[i]->fitness < ws[best]->fitness) best = i;

    const auto ending = std::chrono::steady_clock::now();

    report(ws[best]->fitness, ws[best]->solucao, std::chrono::duration<double>(ending - starting).count());
}

int SimulatedAnnealing::anneal(Workspace &ws)
{
    const int n = _config->n;
    const int m = _config->m;
    const auto& word_t = _config->word_t;
    const auto& mutaveis = _config->mutaveis;
    auto& dist = ws.dist;
    auto& solucao = ws.solucao;
    auto& candidato = ws.candidato;
    auto& rnd_pos = ws.rnd_pos;
    auto& rnd_word = ws.rnd_word;
    auto& p = ws.p;
    auto& gen = ws.gen;
    Anel *const anel = ws.anel;

	int fitness {};
	double T = TMAX;

    candidato = solucao;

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

        // colaboracao no anel (somente na versao paralela)
        if(anel)
        {
            // envia a solucao corrente para a proxima thread se ela for melhor que a que esta na caixa
            Caixa &prox = anel->caixas[(ws.id + 1) % anel->num_threads];
            {
                std::lock_guard<std::mutex> lock(prox.mtx);
                if(fitness < prox.fitness)
                {
                    prox.fitness = fitness;
                    std::copy(candidato.begin(), candidato.end(), prox.s.begin());
                    std::copy(dist.begin(), dist.end(), prox.dist.begin());
                }
            }

            // recebe a solucao da thread anterior e a aceita pelo criterio de Metropolis
            Caixa &minha = anel->caixas[ws.id];
            {
                std::lock_guard<std::mutex> lock(minha.mtx);
                if(minha.fitness != std::numeric_limits<int>::max())
                {
                    const int delta = minha.fitness - fitness;
                    if(delta <= 0 || p(gen) < exp(-delta / T))
                    {
                        fitness = minha.fitness;
                        std::copy(minha.s.begin(), minha.s.end(), candidato.begin());
                        std::copy(minha.dist.begin(), minha.dist.end(), dist.begin());
                        if(fitness < bestfit)
                        {
                            bestfit = fitness;
                            std::copy(candidato.begin(), candidato.end(), solucao.begin());
                        }
                    }
                    minha.fitness = std::numeric_limits<int>::max();
                }
            }
        }

		T *= red;
	}

    ws.fitness = bestfit;
    return bestfit;
}

void SimulatedAnnealing::report(int fitness, const std::string& solucao, double seconds)
{
    std::cout << "fitness = " << fitness << '\n';

	std::cout.precision(7);
	std::cout.setf(std::ios_base::fixed);
	std::cout << "seconds = " << seconds << '\n';

	if(check(solucao) != fitness)
		std::cerr << "FITNESS INCONSISTENTE\n";
}

int SimulatedAnnealing::check(const std::string& s)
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