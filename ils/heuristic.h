#pragma once

#include <random>
#include <vector>
#include <immintrin.h>
#include <memory>

namespace csp
{

inline constexpr int ALIGNMENT = 32;
inline constexpr int L = 16;
inline constexpr double zero = 1e-2, red = 0.99, cte = 0.3;
inline constexpr int MAX_ITER = 100;
inline constexpr int MAX_VEZES = MAX_ITER / 10;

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

	int eval_move(int pos, char from, char to);

	void apply_move(int pos, char from, char to);

	int local_search(char *s);

	std::unique_ptr<Config> _config;
};

}