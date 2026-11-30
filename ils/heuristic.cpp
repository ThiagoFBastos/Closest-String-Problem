#include "heuristic.h"

#include <iostream>
#include <chrono>
#include <fstream>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <string>
#include <immintrin.h>

namespace csp
{

namespace
{

using V = __m256i;

template <typename T>
T* aligned_alloc_or_die(std::size_t bytes)
{
	void *ptr = nullptr;
	if(posix_memalign(&ptr, ALIGNMENT, bytes) != 0)
	{
		std::cerr << "falha ao alocar memoria\n";
		exit(1);
	}
	return static_cast<T*>(ptr);
}

void erro_instancia(const char *filename, const char *motivo)
{
	std::cerr << "instancia " << filename << " invalida: " << motivo << '\n';
	exit(1);
}

inline V carrega(const void *ptr) { return _mm256_load_si256(static_cast<const V*>(ptr)); }

inline void guarda(void *ptr, V v) { _mm256_store_si256(static_cast<V*>(ptr), v); }

inline V set(int x) { return _mm256_set1_epi16(static_cast<short>(x)); }

// numero de lanes de 16 bits iguais (movemask devolve 2 bits por lane)
inline int iguais(V a, V b)
{
	return __builtin_popcount(static_cast<unsigned>(_mm256_movemask_epi8(_mm256_cmpeq_epi16(a, b)))) / 2;
}

void copy_chars(char *dest, const char *src, int cnt)
{
	constexpr int STEP = 32;

	for (int i = 0; i < cnt; i += STEP)
		guarda(&dest[i], carrega(&src[i]));
}

// fitness apos o movimento e quantas strings ficam nessa distancia (criterio de desempate)
struct Avaliacao { int fitness, cnt; };

// calcula em nd as distancias apos trocar from -> to na coluna row e avalia o resultado.
// cada distancia muda no maximo +-1, logo o novo maximo e fitness+1, fitness ou fitness-1
template <int NV>
inline Avaliacao eval_move(const V *d, V *nd, const unsigned short *row, int nv,
                           char from, char to, int fitness, int padding)
{
	const int cnt = NV > 0 ? NV : nv;
	const V FROM = set((unsigned char)from), TO = set((unsigned char)to);
	const V UP = set(fitness + 1), EQ = set(fitness);
	int cup = 0, ceq = 0;

	for(int v = 0; v < cnt; ++v)
	{
		const V D = carrega(row + v * L);
		nd[v] = _mm256_add_epi16(d[v], _mm256_sub_epi16(_mm256_cmpeq_epi16(TO, D), _mm256_cmpeq_epi16(FROM, D)));
		cup += iguais(nd[v], UP);
		ceq += iguais(nd[v], EQ);
	}

	if (cup) return {fitness + 1, cup};
	if (ceq) return {fitness, ceq};

	// melhora estrita: todas as strings no maximo cairam; conta as que ficaram em fitness-1
	const V DN = set(fitness - 1);
	int cdn = 0;
	for(int v = 0; v < cnt; ++v) cdn += iguais(nd[v], DN);

	if (fitness - 1 == 0) cdn -= padding; // lanes de preenchimento tem distancia 0
	return {fitness - 1, cdn};
}

}

Config::Config(const char* filename)
    : word(nullptr)
    , w(nullptr)
    , tmp0(nullptr)
    , tmp1(nullptr)
    , dist(nullptr)
    , dist_nova(nullptr)
    , solucao(nullptr)
    , gen(std::chrono::steady_clock::now().time_since_epoch().count())
    , p(0, 1)
{
	load(filename);
}

void Config::load(const char *filename)
{
	std::fstream fs(filename, std::ios_base::in);

	if(!fs.is_open())
	{
		std::cerr << "o arquivo " << filename << " nao foi aberto\n";
		exit(1);
	}

	if(!(fs >> a >> n >> m) || a <= 0 || n <= 0 || m <= 0)
		erro_instancia(filename, "cabecalho (a n m) ausente ou nao positivo");

	// as distancias sao guardadas em 16 bits e fitness + 1 precisa caber
	if(m >= 65535)
		erro_instancia(filename, "m grande demais para distancias de 16 bits");

	alpha.resize(a);
	k = m + (ALIGNMENT - m % ALIGNMENT) % ALIGNMENT;
	l = n + (L  - n % L) % L;

	word = aligned_alloc_or_die<char>(l * m * sizeof(char));
	w = aligned_alloc_or_die<unsigned short>(l * m * sizeof(unsigned short));

	memset(word, 0, sizeof(char) * m * l);
	memset(w, 0, sizeof(unsigned short) * m * l);

	for(int i = 0; i < a; ++i)
		if(!(fs >> alpha[i])) erro_instancia(filename, "alfabeto incompleto");

	for(int i = 0; i < n; ++i)
	{
		std::string s;
		if(!(fs >> s) || static_cast<int>(s.size()) < m)
			erro_instancia(filename, "string ausente ou menor que m");
		for(int j = 0; j < m; ++j)
		{
			word[j * l + i] = s[j];
			w[j * l + i] = static_cast<unsigned char>(s[j]);
		}
	}

	rnd_word = std::uniform_int_distribution<int>(0, n - 1);

	// colunas com um unico caractere nao podem ser alteradas pela perturbacao nem pela busca local
	mutaveis.clear();
	for(int j = 0; j < m; ++j)
	{
		const char *col = &word[j * l];
		if(std::any_of(col + 1, col + n, [&](char c) { return c != col[0]; }))
			mutaveis.push_back(j);
	}

	// sorteia um indice de mutaveis (nao uma posicao qualquer)
	rnd_pos = std::uniform_int_distribution<int>(0, std::max<int>(0, static_cast<int>(mutaveis.size()) - 1));

	solucao   = aligned_alloc_or_die<char>(k);
	tmp0      = aligned_alloc_or_die<char>(k);
	tmp1      = aligned_alloc_or_die<char>(k);
	dist      = aligned_alloc_or_die<unsigned short>(l * sizeof(unsigned short));
	dist_nova = aligned_alloc_or_die<unsigned short>(l * sizeof(unsigned short));

	memset(solucao, 0, k * sizeof(char));
	memset(tmp0, 0, k * sizeof(char));
	memset(tmp1, 0, k * sizeof(char));

	// limite inferior: para quaisquer i, j vale d(S_i, S_j) <= d(S_i, T) + d(T, S_j).
	// dist recebe as distancias de S_i a todas as strings (lanes de preenchimento sao ignoradas)
	const V ONE = set(1);
	lb = 0;
	for(int i = 0; i < n; ++i)
	{
		memset(dist, 0, l * sizeof(unsigned short));
		for(int j = 0; j < m; ++j)
		{
			const unsigned short *row = &w[j * l];
			const V S = set(row[i]);
			for(int v = 0; v < l; v += L)
				guarda(&dist[v], _mm256_add_epi16(_mm256_add_epi16(carrega(&dist[v]), ONE), _mm256_cmpeq_epi16(carrega(row + v), S)));
		}
		for(int i2 = i + 1; i2 < n; ++i2) lb = std::max(lb, (dist[i2] + 1) / 2);
	}

	fs.close();
}

Config::~Config()
{
	free(word);
	free(w);
	free(tmp0);
	free(tmp1);
	free(dist);
	free(dist_nova);
	free(solucao);
}

ILS::ILS(std::unique_ptr<Config> config)
	: _config(std::move(config))
{

}

ILS::~ILS() = default;

template <int NV>
int ILS::local_search(char *s, double T0)
{
	Config &cfg = *_config;
	char *tmp1 = cfg.tmp1;
	const char *word = cfg.word;
	unsigned short *dist = cfg.dist;
	const unsigned short *w = cfg.w;
	const int columns = cfg.l;
	const int m = cfg.m;
	const int n = cfg.n;
	const int lb = cfg.lb;
	const int nv = NV > 0 ? NV : columns / L;
	const int padding = columns - n;
	auto& gen = cfg.gen;
	auto& p = cfg.p;
	auto& rnd_pos = cfg.rnd_pos;
	auto& rnd_word = cfg.rnd_word;

	// com NV fixo as distancias ficam em registradores; no caso geral usam os buffers do Config
	V reg_d[NV > 0 ? NV : 1], reg_nd[NV > 0 ? NV : 1];
	V *const d = NV > 0 ? reg_d : reinterpret_cast<V*>(cfg.dist);
	V *const nd = NV > 0 ? reg_nd : reinterpret_cast<V*>(cfg.dist_nova);

	copy_chars(tmp1, s, m);

	const V ONE = set(1);
	for (int v = 0; v < nv; ++v) d[v] = _mm256_setzero_si256();

	for (int j = 0; j < m; ++j)
	{
		const V S = set((unsigned char)s[j]);
		const unsigned short *row = &w[j * columns];
		for (int v = 0; v < nv; ++v)
			d[v] = _mm256_add_epi16(_mm256_add_epi16(d[v], ONE), _mm256_cmpeq_epi16(carrega(row + v * L), S));
	}

	for (int v = 0; v < nv; ++v) guarda(&dist[v * L], d[v]);
	for (int i = n; i < columns; ++i) dist[i] = 0;
	for (int v = 0; v < nv; ++v) d[v] = carrega(&dist[v * L]);

	int fitness = *std::max_element(dist, dist + n);
	int cnt = static_cast<int>(std::count(dist, dist + n, fitness));

	int bestfit = fitness, bestcnt = cnt;

	// sem colunas mutaveis so existe uma solucao possivel com caracteres das colunas
	if(bestfit <= lb || cfg.mutaveis.empty()) return bestfit;

	const int *mutaveis = cfg.mutaveis.data();

	double T = T0;

	const int MAX_ITERACOES = static_cast<int>(m * cte);

	while(T > zero)
	{
		const double THRESHOLD = exp(-1.0 / T);

		for(int i = 0; i < MAX_ITERACOES; ++i)
		{
			const int pos = mutaveis[rnd_pos(gen)];
			const char from = tmp1[pos], to = word[pos * columns + rnd_word(gen)];

			if(from == to)
				continue;

			const Avaliacao nova = eval_move<NV>(d, nd, &w[pos * columns], nv, from, to, fitness, padding);

			// comparacao lexicografica (fitness, cnt): empates no fitness sao decididos por cnt
			const bool nao_piora = nova.fitness < fitness || (nova.fitness == fitness && nova.cnt <= cnt);

			if(nao_piora || p(gen) < THRESHOLD)
			{
				tmp1[pos] = to;
				fitness = nova.fitness;
				cnt = nova.cnt;
				if (fitness < bestfit || (fitness == bestfit && cnt < bestcnt))
				{
					bestfit = fitness;
					bestcnt = cnt;
					copy_chars(s, tmp1, m);
					if (bestfit <= lb) return bestfit; // otimo comprovado
				}
				for (int v = 0; v < nv; ++v) d[v] = nd[v];
			}
		}

		T *= red;
	}

	return bestfit;
}

void ILS::run()
{
	const auto starting = std::chrono::steady_clock::now();

	char *solucao = _config->solucao;
	char *tmp0 = _config->tmp0;
	const int m = _config->m;
	const int lb = _config->lb;

	const double T_INICIAL = -1.0 / std::log(P0_INICIAL);
	const double T_REINICIO = -1.0 / std::log(P0_REINICIO);

	// especializa a busca local para o numero de vetores de distancias (ate 4 => n <= 64)
	int (ILS::*busca)(char*, double);
	switch(_config->l / L)
	{
		case 1:  busca = &ILS::local_search<1>; break;
		case 2:  busca = &ILS::local_search<2>; break;
		case 3:  busca = &ILS::local_search<3>; break;
		case 4:  busca = &ILS::local_search<4>; break;
		default: busca = &ILS::local_search<0>; break;
	}

	_config->initial_solution();

	int fitness = (this->*busca)(solucao, T_INICIAL);
	int nivel = 1, vezes = 1;

	for(int k = 0; k < MAX_ITER && fitness > lb; )
	{
		copy_chars(tmp0, solucao, m);

		perturb(tmp0, nivel);

		const int f = (this->*busca)(tmp0, T_REINICIO);

		// empates sao aceitos para caminhar pelos platos, mas so melhora estrita reinicia os contadores
		if(f <= fitness) std::swap(tmp0, solucao);

		if(f < fitness)
		{
			k = 0;
			nivel = vezes = 1;
			fitness = f;
		}
		else
		{
			++k;
			if(vezes < MAX_VEZES) ++vezes;
			else
			{
				++nivel;
				vezes = 1;
			}
		}
	}

	std::cout << "fitness = " << fitness << '\n';

	const auto ending = std::chrono::steady_clock::now();
	std::cout.precision(7);
	std::cout.setf(std::ios_base :: fixed);
	std::cout << "seconds = " << std::chrono::duration<double>(ending - starting).count() << '\n';

	if(check(solucao) != fitness)
		std::cerr << "FITNESS INCONSISTENTE\n";
}

void ILS::perturb(char *s, int nivel)
{
	auto& pos = _config->mutaveis;
	auto& gen = _config->gen;
	auto& rnd_word = _config->rnd_word;
	const char *word = _config->word;
	const int columns = _config->l;
	const int total = static_cast<int>(pos.size());
	const int cnt = std::min(nivel, total);

	// Fisher-Yates parcial: as cnt primeiras posicoes sao distintas
	for(int i = 0; i < cnt; ++i)
	{
		const int j = std::uniform_int_distribution<int>(i, total - 1)(gen);
		std::swap(pos[i], pos[j]);

		const int c = pos[i];
		char to;
		do to = word[c * columns + rnd_word(gen)]; while(to == s[c]);
		s[c] = to;
	}
}

int ILS::check(const char *s)
{
	int best = 0;
	const int n = _config->n;
	const int m = _config->m;
	const int columns = _config->l;

    for(int i = 0; i < n; ++i)
	{
        int d = 0;
        for (int j = 0; j < m; ++j) d += (_config->word[j * columns + i] != s[j]);
        best = std::max(best, d);
    }

    return best;
}

}
