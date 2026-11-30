#pragma once

#include <random>
#include <vector>
#include <immintrin.h>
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

#define _load   _mm256_load_si256
#define _store  _mm256_store_si256
#define _set    _mm256_set1_epi16
#define _eq     _mm256_cmpeq_epi16
#define _add    _mm256_add_epi16
#define _sub    _mm256_sub_epi16
#define _max    _mm256_max_epu16   

class Config
{
public:
	Config(const char *filename);
	virtual ~Config();

	int n, m, k, l, a;
	int lb; // limite inferior: max_{i<j} ceil(d(S_i, S_j) / 2)
	std::vector<int> mutaveis; // posicoes cuja coluna tem pelo menos 2 caracteres distintos
	char *word;
	unsigned short *w;
	std::vector<char> alpha;
	char *tmp0, *tmp1;
	unsigned short *dist;
	char *solucao;

	std::mt19937 gen;
	std::uniform_real_distribution<double> p;
	std::uniform_int_distribution<int> rnd_pos, rnd_word;

	virtual void initial_solution() = 0;
	
private:
	void load(const char* filename);
};


class ILS 
{
public:
	using V = __m256i;

	ILS(std::unique_ptr<Config> config);
	~ILS();

	void run();

private:
	int check(const char *s);

	int hmax(V v);

	void copy_chars(char *dest, const char *src, int cnt);

	// fitness apos o movimento e quantas strings ficam nessa distancia (criterio de desempate)
	struct Avaliacao { int fitness, cnt; };

	int hsum(V v);

	Avaliacao eval_move(int pos, char from, char to, int fitness);

	void apply_move(int pos, char from, char to);

	int local_search(char *s, double T0);

	void perturb(char *s, int nivel);

	std::unique_ptr<Config> _config;
};

}