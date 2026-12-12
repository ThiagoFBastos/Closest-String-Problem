#pragma once

#include <string>
#include <vector>
#include <random>
#include <memory>

namespace csp
{

inline constexpr double zero = 1e-3;
inline constexpr double red = 0.99;
inline constexpr double TMAX = 500;

// numero padrao de threads da versao paralela
inline constexpr int NUM_THREADS = 8;

// estado mutavel de uma busca (uma instancia por thread) e anel de troca entre threads
struct Workspace;
struct Anel;

// dados da instancia: somente leitura durante a busca
class Config
{
public:
	Config(const char *filename);
	virtual ~Config();

	Config(const Config&) = delete;
	Config& operator=(const Config&) = delete;

	int n, m, a;

	std::vector<int> mutaveis; // posicoes cuja coluna tem pelo menos 2 caracteres distintos
	std::vector<std::string> word_t;
	std::vector<char> alpha;

	std::mt19937 gen;
	std::uniform_real_distribution<double> p;
	std::uniform_int_distribution<int> rnd_pos, rnd_word; // rnd_pos sorteia um indice de mutaveis

	// escreve em solucao (m caracteres) a solucao inicial usando o gerador gen
	virtual void initial_solution(std::string& solucao, std::mt19937 &gen) = 0;

private:
	void load(const char* filename);
};

class SimulatedAnnealing
{
public:
    SimulatedAnnealing(std::unique_ptr<Config> cfg);

    void run();

    // num_threads SA independentes; a cada temperatura cada thread envia sua solucao corrente
    // para a proxima do anel e aceita (Metropolis) a que recebeu da anterior
    void run_parallel(int num_threads = NUM_THREADS);

private:

    // laco do SA a partir de ws.solucao; devolve o melhor fitness (tambem em ws.fitness)
    int anneal(Workspace &ws);

    void report(int fitness, const std::string& solucao, double seconds);

    int check(const std::string& s);

    std::unique_ptr<Config> _config;
};

}
