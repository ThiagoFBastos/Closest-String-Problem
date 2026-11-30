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

namespace csp
{

namespace
{

template <typename T>
T* aligned_alloc_or_die(std::size_t bytes)
{
	void *ptr = nullptr;
	if(posix_memalign(&ptr, ALIGNMENT, bytes) != 0) {
		std::cerr << "falha ao alocar memoria\n";
		exit(1);
	}
	return static_cast<T*>(ptr);
}

}

Config::Config(const char* filename)
    : word(nullptr)
    , w(nullptr)
    , tmp0(nullptr)
    , tmp1(nullptr)
    , dist(nullptr)
    , solucao(nullptr)
    , gen(std::chrono::steady_clock::now().time_since_epoch().count())
    , p(0, 1)
{
	load(filename);
}

void Config::load(const char *filename)
{
	std::fstream fs(filename, std::ios_base::in);

	if(!fs.is_open()) {
		std::cerr << "nao foi aberto\n";
		exit(1);
	}

	fs >> a >> n >> m;

	alpha.resize(a);
	k = m + (ALIGNMENT - m % ALIGNMENT) % ALIGNMENT;
	l = n + (L  - n % L) % L;

	word = aligned_alloc_or_die<char>(l * m * sizeof(char));
	w = aligned_alloc_or_die<unsigned short>(l * m * sizeof(unsigned short));

	memset(word, 0, sizeof(char) * m * l);
	memset(w, 0, sizeof(unsigned short) * m * l);

	for(int i = 0; i < a; ++i) fs >> alpha[i];

	for(int i = 0; i < n; ++i) {
		std::string s;
		fs >> s;
		for(int j = 0; j < m; ++j) {
			word[j * l + i] = s[j];
			w[j * l + i] = static_cast<unsigned char>(s[j]);
		}
	}

	rnd_pos = std::uniform_int_distribution<int>(0, m - 1);
	rnd_word = std::uniform_int_distribution<int>(0, n - 1);

	// colunas com um unico caractere nao podem ser alteradas pela perturbacao
	mutaveis.clear();
	for(int j = 0; j < m; ++j) {
		const char *col = &word[j * l];
		if(std::any_of(col + 1, col + n, [&](char c) { return c != col[0]; }))
			mutaveis.push_back(j);
	}

	// limite inferior: para quaisquer i, j vale d(S_i, S_j) <= d(S_i, T) + d(T, S_j)
	std::vector<int> pares(n * n, 0);
	for(int j = 0; j < m; ++j) {
		const char *col = &word[j * l];
		for(int i = 0; i < n; ++i)
			for(int i2 = i + 1; i2 < n; ++i2)
				pares[i * n + i2] += (col[i] != col[i2]);
	}
	lb = 0;
	for(int d : pares) lb = std::max(lb, (d + 1) / 2);

	solucao = aligned_alloc_or_die<char>(k);
	tmp0    = aligned_alloc_or_die<char>(k);
	tmp1    = aligned_alloc_or_die<char>(k);
	dist    = aligned_alloc_or_die<unsigned short>(l * sizeof(unsigned short));

	memset(solucao, 0, k * sizeof(char));
	memset(tmp0, 0, k * sizeof(char));
	memset(tmp1, 0, k * sizeof(char));

	fs.close();
}

Config::~Config()
{
	free(word);
	free(w);
	free(tmp0);
	free(tmp1);
	free(dist);
	free(solucao);
}

ILS::ILS(std::unique_ptr<Config> config)
	: _config(std::move(config))
{

}

ILS::~ILS() = default;

void ILS::run()
{
	const auto starting = std::chrono::steady_clock::now();

	char *solucao = _config->solucao;
	char *tmp0 = _config->tmp0;
	const int m = _config->m;
	const int lb = _config->lb;

	const double T_INICIAL = -1.0 / std::log(P0_INICIAL);
	const double T_REINICIO = -1.0 / std::log(P0_REINICIO);

	_config->initial_solution();

	int fitness = local_search(solucao, T_INICIAL);
	int nivel = 1, vezes = 1;

	for(int k = 0; k < MAX_ITER && fitness > lb; ) {

		copy_chars(tmp0, solucao, m);

		perturb(tmp0, nivel);

		int f = local_search(tmp0, T_REINICIO);

		// empates sao aceitos para caminhar pelos platos, mas so melhora estrita reinicia os contadores
		if(f <= fitness) std::swap(tmp0, solucao);

		if(f < fitness) {
			k = 0;
			nivel = vezes = 1;
			fitness = f;
		} else {
			++k;
			if(vezes < MAX_VEZES) ++vezes;
			else {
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
	const int l = _config->l;
	const int total = static_cast<int>(pos.size());
	const int cnt = std::min(nivel, total);

	// Fisher-Yates parcial: as cnt primeiras posicoes sao distintas
	for(int i = 0; i < cnt; ++i) {
		const int j = std::uniform_int_distribution<int>(i, total - 1)(gen);
		std::swap(pos[i], pos[j]);

		const int c = pos[i];
		char to;
		do to = word[c * l + rnd_word(gen)]; while(to == s[c]);
		s[c] = to;
	}
}

int ILS::check(const char *s)
{
	int best = 0;
	const int n = _config->n;
	const int m = _config->m;
	const int l = _config->l;

    for (int i = 0; i < n; ++i) {
        int d = 0;
        for (int j = 0; j < m; ++j) d += (_config->word[j * l + i] != s[j]);
        best = std::max(best, d);
    }

    return best;
}

int ILS::hmax(V v)
{
	__m128i a = _mm_max_epu16(_mm256_castsi256_si128(v),
                              _mm256_extracti128_si256(v, 1));
    a = _mm_xor_si128(a, _mm_set1_epi16(-1));
    a = _mm_minpos_epu16(a);
    return 0xFFFF ^ (_mm_cvtsi128_si32(a) & 0xFFFF);
}

void ILS::copy_chars(char *dest, const char *src, int cnt)
{
	constexpr int STEP = 32;

	for (int i = 0; i < cnt; i += STEP)
        _store((V*)&dest[i], _load((const V*)&src[i]));
}

int ILS::hsum(V v)
{
	// soma as 16 lanes de 16 bits (cada uma <= 65535 / L, sem overflow em 32 bits)
	__m256i s = _mm256_madd_epi16(v, _set(1));
	__m128i a = _mm_add_epi32(_mm256_castsi256_si128(s), _mm256_extracti128_si256(s, 1));
	a = _mm_add_epi32(a, _mm_shuffle_epi32(a, _MM_SHUFFLE(1, 0, 3, 2)));
	a = _mm_add_epi32(a, _mm_shuffle_epi32(a, _MM_SHUFFLE(2, 3, 0, 1)));
	return _mm_cvtsi128_si32(a);
}

ILS::Avaliacao ILS::eval_move(int pos, char from, char to, int fitness)
{
	// cada distancia muda no maximo +-1, logo o novo maximo e fitness+1, fitness ou fitness-1
	const int l = _config->l;
	const int n = _config->n;
	V FROM = _set((unsigned char)from), TO = _set((unsigned char)to);
	V UP = _set(fitness + 1), EQ = _set(fitness);
	V CUP = _mm256_setzero_si256(), CEQ = _mm256_setzero_si256();
    const unsigned short* row = &_config->w[pos * l];
	unsigned short* dist = _config->dist;

    for (int i = 0; i < l; i += L) {
        V D = _load((const V*)(row + i));
        V d = _add(_load((V*)&dist[i]), _sub(_eq(TO, D), _eq(FROM, D)));
        CUP = _sub(CUP, _eq(d, UP));
        CEQ = _sub(CEQ, _eq(d, EQ));
    }

	if (const int c = hsum(CUP)) return {fitness + 1, c};
	if (const int c = hsum(CEQ)) return {fitness, c};

	// melhora estrita: todas as strings no maximo cairam; conta as que ficaram em fitness-1
	V DN = _set(fitness - 1), CDN = _mm256_setzero_si256();
    for (int i = 0; i < l; i += L) {
        V D = _load((const V*)(row + i));
        V d = _add(_load((V*)&dist[i]), _sub(_eq(TO, D), _eq(FROM, D)));
        CDN = _sub(CDN, _eq(d, DN));
    }

	int c = hsum(CDN);
	if (fitness - 1 == 0) c -= l - n; // lanes de preenchimento tem distancia 0
	return {fitness - 1, c};
}

void ILS::apply_move(int pos, char from, char to)
{
	const int l = _config->l;
	V FROM = _set((unsigned char)from), TO = _set((unsigned char)to);
    const unsigned short* row = &_config->w[pos * l];
	unsigned short* dist = _config->dist;

    for (int i = 0; i < l; i += L) {
        V D = _load((const V*)(row + i));
        V d = _load((V*)&dist[i]);
        _store((V*)&dist[i], _add(d, _sub(_eq(TO, D), _eq(FROM, D))));
    }
}

int ILS::local_search(char *s, double T0)
{
	int fitness = 0;
	char *tmp1 = _config->tmp1;
	char *word = _config->word;
	unsigned short *dist = _config->dist;
	unsigned short *w = _config->w;
	const int l = _config->l;
	const int m = _config->m;
	const int n = _config->n;
	const int lb = _config->lb;
	auto& gen = _config->gen;
	auto& p = _config->p;
	auto& rnd_pos = _config->rnd_pos;
	auto& rnd_word = _config->rnd_word;

	copy_chars(tmp1, s, m);

	V ZERO = _mm256_setzero_si256(), ONE = _set(1);
	for (int i = 0; i < l; i += L) _store((V*)&dist[i], ZERO);

	for (int j = 0; j < m; ++j) {
		V S = _set((unsigned char)s[j]);
		for (int i = 0; i < l; i += L) {
			V D = _load((const V*)&w[l * j + i]);
			V d = _load((V*)&dist[i]);
			_store((V*)&dist[i], _add(_add(d, ONE), _eq(D, S)));
		}
	}

	for (int i = n; i < l; ++i) dist[i] = 0;

	for(int i = 0; i < n; ++i) if(dist[i] > fitness) fitness = dist[i];

	int cnt = static_cast<int>(std::count(dist, dist + n, fitness));

	int bestfit = fitness, bestcnt = cnt;

	if(bestfit <= lb) return bestfit;

	double T = T0;

	const int MAX_ITERACOES = static_cast<int>(m * cte);

	while(T > zero) {
		const double THRESHOLD = exp(-1.0 / T);

		for(int i = 0; i < MAX_ITERACOES; ++i) {
			const int pos = rnd_pos(gen);
			const char from = tmp1[pos], to = word[pos * l + rnd_word(gen)];

			if(from == to)
				continue;

			const Avaliacao nova = eval_move(pos, from, to, fitness);

			// comparacao lexicografica (fitness, cnt): empates no fitness sao decididos por cnt
			const bool nao_piora = nova.fitness < fitness || (nova.fitness == fitness && nova.cnt <= cnt);

			if (nao_piora || p(gen) < THRESHOLD) {
				tmp1[pos] = to;
				fitness = nova.fitness;
				cnt = nova.cnt;
				if (fitness < bestfit || (fitness == bestfit && cnt < bestcnt)) {
					bestfit = fitness;
					bestcnt = cnt;
					copy_chars(s, tmp1, m);
					if (bestfit <= lb) return bestfit; // otimo comprovado
				}
				apply_move(pos, from, to);
			}
		}

		T *= red;
	}

	return bestfit;
}
}
