#pragma once

#include <cstdlib>
#include <string>
#include <vector>
#include <random>
#include <memory>

namespace csp
{

// SA 1 a 4: cada movimento muda a maior distancia em no maximo 1, por isso com T acima de 1 pioras demais sao aceitas
// e a busca quase nao progride
inline constexpr double zero = 0.03;
inline constexpr double red = 0.9982;
inline constexpr double TMAX = 0.3;

// SA guiado pelo maximo suave F = ln(soma exp(beta * d_i)) / beta (SA 5 a 8), como a busca local do ILS 5 a 8.
// beta cresce conforme a temperatura cai: baixo, F considera todas as strings; alto, aproxima a maior distancia.
// o beta final e maior que o do ILS porque ha um unico resfriamento: nao ha outra busca para escapar quando o
// minimo de F nao coincide com a menor distancia maxima.
// F varia bem menos que 1 por movimento, por isso as temperaturas sao menores
inline constexpr double BETA_INICIAL = 0.2, BETA_FINAL = 2.0, T0_SUAVE = 0.03, TF_SUAVE = 0.0005, RED_SUAVE = 0.99;

// movimentos por temperatura = VEZES_M * m; no total, quase o mesmo numero de movimentos do SA 1 a 4
inline constexpr int VEZES_M = 3;

inline constexpr int ALIGNMENT = 32;
inline constexpr int L = 16; // distancias de 16 bits por vetor

// criterio que guia o SA
enum class Criterio
{
	Maximo,     // maior distancia
	MaximoSuave // F: considera as distancias de todas as strings
};

// memoria alinhada para SIMD
struct Libera { void operator()(void *ptr) const { std::free(ptr); } };

template <typename T>
using Alinhado = std::unique_ptr<T[], Libera>;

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

	// preenchidos por prepara
	int l = 0;                  // n arredondado para um multiplo de L
	int lb = 0;                 // limite inferior: max_{i<j} ceil(d(S_i, S_j) / 2)
	Alinhado<unsigned short> w; // word_t com l caracteres de 16 bits por coluna

	std::mt19937 gen;
	std::uniform_real_distribution<double> p;
	std::uniform_int_distribution<int> rnd_pos, rnd_word; // rnd_pos sorteia um indice de mutaveis

	// escreve em solucao (m caracteres) a solucao inicial usando o gerador gen
	virtual void initial_solution(std::string& solucao, std::mt19937 &gen) = 0;

private:
	void load(const char* filename);

	// calcula o limite inferior e as colunas alinhadas para SIMD
	void prepara();
};

class SimulatedAnnealing
{
public:
    SimulatedAnnealing(std::unique_ptr<Config> cfg, Criterio criterio = Criterio::Maximo);

    void run();

    // num_threads SA independentes; a cada temperatura cada thread envia sua solucao corrente
    // para a proxima do anel e aceita (Metropolis) a que recebeu da anterior
    void run_parallel(int num_threads = NUM_THREADS);

private:

    // executa o SA do criterio escolhido; devolve o melhor fitness (tambem em ws.fitness)
    int busca(Workspace &ws);

    // laco do SA a partir de ws.solucao; devolve o melhor fitness.
    // NV = numero de vetores de L distancias (l / L); NV = 0 => tamanho definido em tempo de execucao
    template <int NV>
    int anneal(Workspace &ws);

    // escolhe a especializacao de anneal para a instancia
    int busca_maximo(Workspace &ws);

    // mesmo laco, mas aceita os movimentos pela variacao do maximo suave F. a melhor solucao continua sendo a de
    // menor distancia maxima
    template <int NV>
    int anneal_suave(Workspace &ws);

    // escolhe a especializacao de anneal_suave para a instancia
    int busca_suave(Workspace &ws);

    void report(int fitness, const std::string& solucao, double seconds);

    int check(const std::string& s);

    std::unique_ptr<Config> _config;
    Criterio _criterio;
};

}
