#include <iostream>
#include <random>
#include <string>
#include <vector>
#include <chrono>
#include <fstream>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <immintrin.h>
#include <utility>

#define DEBUG

typedef __m256i V;
constexpr int ALIGNMENT = 32;
constexpr int L = 16;

#define _load   _mm256_load_si256
#define _store  _mm256_store_si256
#define _set    _mm256_set1_epi16
#define _eq     _mm256_cmpeq_epi16
#define _add    _mm256_add_epi16
#define _sub    _mm256_sub_epi16
#define _max    _mm256_max_epu16   

#ifdef DEBUG
long long A = std::chrono::steady_clock::now().time_since_epoch().count();
#endif

constexpr double zero = 1e-2, red = 0.99, cte = 0.3;
constexpr int MAX_ITER = 100;
constexpr int MAX_VEZES = MAX_ITER / 10;

std::mt19937 gen(std::chrono::steady_clock::now().time_since_epoch().count());
std::uniform_real_distribution<double> p(0, 1);
std::uniform_int_distribution<int> rnd_pos, rnd_word;

int n, m, k, l, a;
char *word;
unsigned short *w;
std::vector<char> alpha;

static int check(const char* s) {
    int best = 0;
    for (int i = 0; i < n; ++i) {
        int d = 0;
        for (int j = 0; j < m; ++j) d += (word[j * l + i] != s[j]);
        best = std::max(best, d);
    }
    return best;
}

static inline int hmax(V v) {
    __m128i a = _mm_max_epu16(_mm256_castsi256_si128(v),
                              _mm256_extracti128_si256(v, 1));
    a = _mm_xor_si128(a, _mm_set1_epi16(-1));
    a = _mm_minpos_epu16(a);
    return 0xFFFF ^ (_mm_cvtsi128_si32(a) & 0xFFFF);
}

static void load(const char* filename) {
	std::fstream fs(filename, std::ios_base::in);

	fs.sync_with_stdio(false);
	
	if(!fs.is_open()) {
		std::cout << "nao foi aberto\n";
		exit(0);
	}
	
	fs >> a >> n >> m;

	alpha.resize(a);
	k = m + (ALIGNMENT - m % ALIGNMENT) % ALIGNMENT;
	l = n + (L  - n % L) % L;

	word = new char[l * m];
	std::ignore = posix_memalign((void**)&w, ALIGNMENT, l * m * sizeof(unsigned short));

	memset(word, 0, sizeof(char) * m * l);
	memset(w, 0, sizeof(unsigned short) * m * l);

	for(int i = 0; i < a; ++i) fs >> alpha[i];
	
	for(int i = 0; i < n; ++i) {
		std::string s;
		fs >> s;
		for(int j = 0; j < m; ++j) w[j * l + i] = word[j * l + i] = s[j];
	}
	
	fs.close();
}

static inline void solucao_inicial(char* s) {
	for(int i = 0; i < m; ++i) s[i] = word[i * l + rnd_word(gen)];
}

static inline void copy_chars(char* dest, const char* src, int cnt) {
    for (int i = 0; i < cnt; i += 32)
        _store((V*)&dest[i], _load((const V*)&src[i]));
}

char *tmp0, *tmp1;
unsigned short *dist;

static inline int eval_move(int pos, char from, char to) {
    V FROM = _set((unsigned char)from), TO = _set((unsigned char)to), MX = _mm256_setzero_si256();
    const unsigned short* row = &w[pos * l];
    for (int i = 0; i < l; i += L) {
        V D = _load((const V*)(row + i));
        V d = _add(_load((V*)&dist[i]), _sub(_eq(TO, D), _eq(FROM, D)));
        MX = _max(MX, d);
    }
    return hmax(MX);
}

static inline void apply_move(int pos, char from, char to) {
    V FROM = _set((unsigned short)from), TO = _set((unsigned short)to);
    const unsigned short* row = &w[pos * l];
    for (int i = 0; i < l; i += L) {
        V D = _load((const V*)(row + i));
        V d = _load((V*)&dist[i]);
        _store((V*)&dist[i], _add(d, _sub(_eq(TO, D), _eq(FROM, D))));
    }
}

static int SA(char* s) {
	double T = 0.1;
	int fitness = 0;
	
	copy_chars(tmp1, s, m);

	V ZERO = _mm256_setzero_si256(), ONE = _set(1);
	for (int i = 0; i < l; i += L) _store((V*)&dist[i], ZERO);

	for (int j = 0; j < m; ++j) {
		V S = _set(s[j]);
		for (int i = 0; i < l; i += L) {
			V D = _load((const V*)&w[l * j + i]);
			V d = _load((V*)&dist[i]);
			_store((V*)&dist[i], _add(_add(d, ONE), _eq(D, S)));
		}
	}

	for (int i = n; i < l; ++i) dist[i] = 0;

	for(int i = 0; i < n; ++i) if(dist[i] > fitness) fitness = dist[i];	

	int bestfit = fitness;
	constexpr double ACCEPTABLE_PERCENTILE = 0.95;
	constexpr double INCREASING_PERCENTILE = 1.1;

	while(true) {
		const double THRESHOLD = exp(-1.0 / T);
		int aceito = 0;

		for(int i = 0; i < m; ++i) {
			const int pos = rnd_pos(gen);
			const char from = tmp1[pos], to = word[pos * l + rnd_word(gen)];
			const int delta = eval_move(pos, from, to) - fitness;

			if(delta <= 0 || p(gen) < THRESHOLD) ++aceito;
		}

		if(aceito >= ACCEPTABLE_PERCENTILE * m) break;

		T *= INCREASING_PERCENTILE;
	}

	const int MAX_ITERACOES = static_cast<int>(m * cte);

	while(T > zero) {
		const double THRESHOLD = exp(-1.0 / T);
		
		for(int i = 0; i < MAX_ITERACOES; ++i) {
			const int pos = rnd_pos(gen);
			const char from = tmp1[pos], to = word[pos * l + rnd_word(gen)];

			if(from == to)
				continue;

			const int delta = eval_move(pos, from, to) - fitness;

			if (delta <= 0 || p(gen) < THRESHOLD) {
				tmp1[pos] = to;
				fitness += delta;
				if (fitness < bestfit) { bestfit = fitness; copy_chars(s, tmp1, m); }
				apply_move(pos, from, to);
			}
		}

		T *= red;
	}

	return bestfit;
}

int main(int argc, char* argv[]) {
	char *solucao;
	std::ios_base::sync_with_stdio(false);
	
	load(argv[1]);

	rnd_pos = std::uniform_int_distribution<int>(0, m - 1);
	rnd_word = std::uniform_int_distribution<int>(0, n - 1);
	
	std::ignore = posix_memalign((void**)&solucao, ALIGNMENT, k);
	std::ignore = posix_memalign((void**)&tmp0,    ALIGNMENT, k);
	std::ignore = posix_memalign((void**)&tmp1,    ALIGNMENT, k);
	std::ignore = posix_memalign((void**)&dist,    ALIGNMENT, l * sizeof(unsigned short));

	memset(solucao, 0, k * sizeof(char));
	memset(tmp0, 0, k * sizeof(char));
	memset(tmp1, 0, k * sizeof(char));

	solucao_inicial(solucao);

	int fitness = SA(solucao);
	int nivel = 1, vezes = 1;

	for(int k = 0; k < MAX_ITER; ) {

		copy_chars(tmp0, solucao, m);

		for(int i = 0; i < nivel; ++i) {
			const int pos = rnd_pos(gen);
			tmp0[pos] = word[pos * l + rnd_word(gen)];
		}

		int f = SA(tmp0);

		if(fitness > f) {
			k = 0;
			nivel = vezes = 1;
			fitness = f;
			std::swap(tmp0, solucao);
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
	#ifdef DEBUG
	using namespace std::chrono;
	long long B = std::chrono::steady_clock::now().time_since_epoch().count();
	std::cout.precision(7);
	std::cout.setf(std::ios_base :: fixed);
	std::cout << "seconds = " << 1.0L * system_clock::period::num / system_clock::period::den * (B - A) << '\n';
	#endif

	if(check(solucao) != fitness) 
		std::cerr << "FITNESS INCONSISTENTE\n";

	return 0;
}
