#pragma once

#include <random>
#include <vector>
#include <memory>

namespace csp
{

inline constexpr int ALIGNMENT = 32;
inline constexpr int L = 16;
inline constexpr double zero = 1e-2, red = 0.99, cte = 3.0;
inline constexpr int MAX_ITER = 30;
inline constexpr int MAX_VEZES = MAX_ITER / 10;

// probabilidade de aceitar uma piora (delta = +1) no inicio da busca local:
// alta na primeira chamada, menor nas chamadas apos a perturbacao para nao apaga-la
inline constexpr double P0_INICIAL = 0.5, P0_REINICIO = 0.1;

// busca local guiada pelo maximo suave F = ln(soma exp(beta * d_i)) / beta (ILS 5 a 8).
// beta cresce conforme a temperatura cai: baixo, F considera todas as strings; alto, aproxima a maior distancia.
// F varia bem menos que 1 por movimento, por isso as temperaturas sao menores
inline constexpr double BETA_INICIAL = 0.2, BETA_FINAL = 1.0, T0_SUAVE = 0.03, TF_SUAVE = 0.0005;

// as buscas locais alternam entre duas subidas de beta: a tardia, que so comeca depois desta fracao do
// resfriamento (melhor em strings longas), e a que comeca em T0 (melhor em algumas strings curtas)
inline constexpr double INICIO_SUBIDA = 0.5;

// hill climbing apos cada busca local dos ILS 1 a 4 seriais, trocando um ou dois caracteres por vez.
// avalia no maximo PARES_REFINO * m pares por busca, para custar pouco perto do annealing
inline constexpr int PARES_REFINO = 2000;

// criterio que guia a busca local
enum class BuscaLocal
{
	Maximo,     // (maior distancia, numero de strings nela)
	MaximoSuave // F: considera as distancias de todas as strings
};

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

	// possui memoria crua: copiar causaria double free
	Config(const Config&) = delete;
	Config& operator=(const Config&) = delete;

	int n, m, k, l, a;
	int lb; // limite inferior: max_{i<j} ceil(d(S_i, S_j) / 2)
	std::vector<int> mutaveis; // posicoes cuja coluna tem pelo menos 2 caracteres distintos
	char *word;
	unsigned short *w;
	std::vector<char> alpha;

	std::mt19937 gen;
	std::uniform_real_distribution<double> p;
	std::uniform_int_distribution<int> rnd_pos, rnd_word; // rnd_pos sorteia um indice de mutaveis

	// escreve em solucao (m caracteres) a solucao inicial usando o gerador gen
	virtual void initial_solution(char *solucao, std::mt19937 &gen) = 0;

private:
	void load(const char* filename);
};


class ILS
{
public:
	ILS(std::unique_ptr<Config> config, BuscaLocal tipo_busca = BuscaLocal::Maximo);
	~ILS();

	void run();

	// num_threads ILS independentes; na busca local cada thread envia sua solucao corrente
	// para a proxima do anel e aceita (Metropolis) a que recebeu da anterior
	void run_parallel(int num_threads = NUM_THREADS);

private:
	int check(const char *s);

	// laco do ILS (perturbacao + busca local + aceitacao) a partir de ws.solucao
	int iterated_search(Workspace &ws);

	// NV = numero de vetores de L distancias (l / L); NV = 0 => tamanho definido em tempo de execucao
	template <int NV>
	int local_search(Workspace &ws, char *s, double T0);

	// mesmo annealing de local_search, mas aceita os movimentos pela variacao do maximo suave F.
	// a melhor solucao continua sendo a de menor distancia maxima
	template <int NV>
	int local_search_suave(Workspace &ws, char *s, double T0);

	// hill climbing a partir de s: aplica pares de trocas que diminuem (maior distancia, numero de strings nela)
	// ate nao haver mais nenhum ou acabar o orcamento de pares. devolve a nova maior distancia
	int refina(Workspace &ws, char *s, int fitness);

	void perturb(Workspace &ws, char *s, int nivel);

	void report(int fitness, const char *solucao, double seconds);

	std::unique_ptr<Config> _config;
	BuscaLocal _tipo_busca;
};

}
