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
#include <limits>
#include <thread>
#include <mutex>
#include <atomic>

#ifndef __AVX2__
#error "o ILS precisa de AVX2: compile com -mavx2 ou -march=native em um processador com suporte"
#endif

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
		std::exit(EXIT_FAILURE);
	}
	return static_cast<T*>(ptr);
}

void erro_instancia(const char *filename, const char *motivo)
{
	std::cerr << "instancia " << filename << " invalida: " << motivo << '\n';
	std::exit(EXIT_FAILURE);
}

inline V carrega(const void *ptr) { return _mm256_load_si256(static_cast<const V*>(ptr)); }

inline void guarda(void *ptr, V v) { _mm256_store_si256(static_cast<V*>(ptr), v); }

inline V set(int x) { return _mm256_set1_epi16(static_cast<short>(x)); }

// numero de lanes de 16 bits iguais (movemask devolve 2 bits por lane)
inline int iguais(V a, V b)
{
	return __builtin_popcount(static_cast<unsigned>(_mm256_movemask_epi8(_mm256_cmpeq_epi16(a, b)))) / 2;
}

inline float soma(__m256 v)
{
	const __m128 q = _mm_add_ps(_mm256_castps256_ps128(v), _mm256_extractf128_ps(v, 1));
	const __m128 d = _mm_add_ps(q, _mm_movehl_ps(q, q));
	return _mm_cvtss_f32(_mm_add_ss(d, _mm_movehdup_ps(d)));
}

// mascaras das lanes (de 32 bits) cujo caractere em row e igual a c
inline __m256 mascara(const unsigned short *row, __m256i c)
{
	const __m256i r = _mm256_cvtepu16_epi32(_mm_load_si128(reinterpret_cast<const __m128i*>(row)));
	return _mm256_castsi256_ps(_mm256_cmpeq_epi32(r, c));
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

// Metropolis do maximo suave para uma piora (novo > total): rejeita se u >= P, com P = (novo / total)^-inv.
// exp e log so sao calculados quando os limites de P nao decidem; a decisao e sempre a mesma.
// com r = novo / total, 2(r - 1)/(r + 1) <= ln r <= r - 1, logo
// 1 - inv * (r - 1) <= P <= exp(-y) <= 1 / (1 + y + y^2 / 2), y = 2 * inv * (r - 1)/(r + 1)
inline bool rejeita_piora(double u, double total, double novo, double inv)
{
	constexpr double FOLGA = 1e-9; // bem maior que o erro de arredondamento de P

	const double delta = novo - total;
	const double y = 2 * inv * delta / (novo + total);

	if(u * (1 + y + 0.5 * y * y) >= 1 + FOLGA) return true;
	if(u <= 1 - inv * delta / total - FOLGA) return false;

	return u >= std::exp(-std::log(novo / total) * inv);
}

// F = ln(soma exp(beta * d_i)) / beta, com os expoentes relativos ao maximo para evitar overflow
double maximo_suave(const unsigned short *dist, int n, double beta)
{
	const int maior = *std::max_element(dist, dist + n);
	double total = 0;
	for(int i = 0; i < n; ++i) total += std::exp(beta * (dist[i] - maior));
	return maior + std::log(total) / beta;
}

}

// caixa de entrada de uma thread: a anterior no anel escreve, a dona le e esvazia
struct Caixa
{
	std::mutex mtx;
	int fitness = std::numeric_limits<int>::max(), cnt = 0; // fitness == INT_MAX => vazia
	char *s = nullptr;
	unsigned short *dist = nullptr;

	Caixa() = default;
	Caixa(const Caixa&) = delete;
	Caixa& operator=(const Caixa&) = delete;

	~Caixa()
	{
		if(s) free(s);
		if(dist) free(dist);
	}
};

struct Anel
{
	int num_threads;
	std::unique_ptr<Caixa[]> caixas;
	std::atomic<bool> otimo{false}; // alguma thread atingiu o limite inferior

	Anel(const Config &cfg, int num_threads)
		: num_threads(num_threads)
		, caixas(new Caixa[num_threads])
	{
		for(int i = 0; i < num_threads; ++i)
		{
			caixas[i].s = aligned_alloc_or_die<char>(cfg.k);
			caixas[i].dist = aligned_alloc_or_die<unsigned short>(cfg.l * sizeof(unsigned short));
		}
	}
};

// movimentos possiveis a partir de uma solucao e quanto cada um muda a distancia de cada string
struct Refino
{
	struct Movimento { int coluna; char to; }; // coluna: indice em Config::mutaveis

	const Config &cfg;
	const int passo; // bytes por movimento em delta: n arredondado para vetores completos

	std::vector<char> caracteres; // caracteres distintos de cada coluna mutavel, em sequencia
	std::vector<int> ini;         // inicio de cada coluna em caracteres
	std::vector<Movimento> mov;   // mov[0] e nulo: o par (a, 0) equivale a uma troca so

	char *delta;        // variacoes (-1, 0 ou +1), passo bytes por movimento
	char *folga, *soma; // dist - fitness de cada string, antes e depois do primeiro movimento do par

	Refino(const Config &cfg)
		: cfg(cfg)
		, passo((cfg.n + ALIGNMENT - 1) / ALIGNMENT * ALIGNMENT)
		, ini(1, 0)
	{
		for(const int j : cfg.mutaveis)
		{
			std::string col(&cfg.word[j * cfg.l], cfg.n);
			std::sort(col.begin(), col.end());
			col.erase(std::unique(col.begin(), col.end()), col.end());
			caracteres.insert(caracteres.end(), col.begin(), col.end());
			ini.push_back(static_cast<int>(caracteres.size()));
		}

		// cada coluna tem um movimento a menos que caracteres: o atual da solucao nao conta
		mov.assign(caracteres.size() - cfg.mutaveis.size() + 1, {-1, 0});

		const std::size_t bytes = mov.size() * passo;
		delta = aligned_alloc_or_die<char>(bytes);
		folga = aligned_alloc_or_die<char>(passo);
		soma  = aligned_alloc_or_die<char>(passo);
		memset(delta, 0, bytes);
		memset(folga, -3, passo); // lanes de preenchimento: nem somando 2 chegam a 0
	}

	Refino(const Refino&) = delete;
	Refino& operator=(const Refino&) = delete;

	~Refino()
	{
		if(delta) std::free(delta);
		if(folga) std::free(folga);
		if(soma) std::free(soma);
	}

	char* variacoes(int k) { return &delta[static_cast<std::size_t>(k) * passo]; }

	// refaz os movimentos de uma coluna para o caractere atual de s
	void monta(int coluna, const char *s)
	{
		const int j = cfg.mutaveis[coluna];
		const unsigned short *row = &cfg.w[j * cfg.l];
		const unsigned short from = static_cast<unsigned short>(s[j]);
		int k = ini[coluna] - coluna + 1;

		for(int q = ini[coluna]; q < ini[coluna + 1]; ++q)
		{
			const unsigned short to = static_cast<unsigned short>(caracteres[q]);
			if(to == from) continue;

			char *var = variacoes(k);
			for(int i = 0; i < cfg.n; ++i) var[i] = static_cast<char>((row[i] == from) - (row[i] == to));
			mov[k++] = {coluna, caracteres[q]};
		}
	}
};

struct Workspace
{
	char *solucao, *tmp0, *tmp1;
	unsigned short *dist, *dist_nova; // distancias atuais e apos o movimento avaliado
	float *peso;                      // exp(beta * (dist - base)) de cada string (maximo suave)
	std::vector<int> mutaveis;        // copia propria: a perturbacao a embaralha

	std::mt19937 gen;
	std::uniform_real_distribution<double> p;
	std::uniform_int_distribution<int> rnd_pos, rnd_word;

	bool subida_tardia = true; // subida de beta da proxima busca local (maximo suave)

	std::unique_ptr<Refino> refino; // criado no primeiro uso: nem toda versao refina

	Anel *anel = nullptr; // nullptr => busca serial, sem trocas
	int id = 0;
	int fitness = std::numeric_limits<int>::max(); // resultado da busca

	Workspace(const Config &cfg, const std::mt19937 &gen)
		: mutaveis(cfg.mutaveis)
		, gen(gen)
		, p(cfg.p)
		, rnd_pos(cfg.rnd_pos)
		, rnd_word(cfg.rnd_word)
	{
		solucao   = aligned_alloc_or_die<char>(cfg.k);
		tmp0      = aligned_alloc_or_die<char>(cfg.k);
		tmp1      = aligned_alloc_or_die<char>(cfg.k);
		dist      = aligned_alloc_or_die<unsigned short>(cfg.l * sizeof(unsigned short));
		dist_nova = aligned_alloc_or_die<unsigned short>(cfg.l * sizeof(unsigned short));
		peso      = aligned_alloc_or_die<float>(cfg.l * sizeof(float));

		memset(solucao, 0, cfg.k * sizeof(char));
		memset(tmp0, 0, cfg.k * sizeof(char));
		memset(tmp1, 0, cfg.k * sizeof(char));
	}

	Workspace(const Workspace&) = delete;
	Workspace& operator=(const Workspace&) = delete;

	~Workspace()
	{
		if(solucao) std::free(solucao);
		if(tmp0) std::free(tmp0);
		if(tmp1) std::free(tmp1);
		if(dist) std::free(dist);
		if(dist_nova) std::free(dist_nova);
		if(peso) std::free(peso);
	}
};

Config::Config(const char* filename)
    : word(nullptr)
    , w(nullptr)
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

	unsigned short *dist = aligned_alloc_or_die<unsigned short>(l * sizeof(unsigned short));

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

	free(dist);

	fs.close();
}

Config::~Config()
{
	if(word) free(word);
	if(w) free(w);
}

ILS::ILS(std::unique_ptr<Config> config, BuscaLocal tipo_busca)
	: _config(std::move(config))
	, _tipo_busca(tipo_busca)
{

}

ILS::~ILS() = default;

template <int NV>
int ILS::local_search(Workspace &ws, char *s, double T0)
{
	const Config &cfg = *_config;
	char *tmp1 = ws.tmp1;
	const char *word = cfg.word;
	unsigned short *dist = ws.dist;
	const unsigned short *w = cfg.w;
	const int columns = cfg.l;
	const int m = cfg.m;
	const int n = cfg.n;
	const int lb = cfg.lb;
	const int nv = NV > 0 ? NV : columns / L;
	const int padding = columns - n;
	auto& gen = ws.gen;
	auto& p = ws.p;
	auto& rnd_pos = ws.rnd_pos;
	auto& rnd_word = ws.rnd_word;
	Anel *const anel = ws.anel;

	// com NV fixo as distancias ficam em registradores; no caso geral usam os buffers do Workspace
	V reg_d[NV > 0 ? NV : 1], reg_nd[NV > 0 ? NV : 1];
	V *const d = NV > 0 ? reg_d : reinterpret_cast<V*>(ws.dist);
	V *const nd = NV > 0 ? reg_nd : reinterpret_cast<V*>(ws.dist_nova);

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
	if(bestfit <= lb || ws.mutaveis.empty()) return bestfit;

	const int *mutaveis = ws.mutaveis.data();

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

		// colaboracao no anel (somente na versao paralela)
		if(anel)
		{
			// envia a solucao corrente para a proxima thread se ela for melhor que a que esta na caixa
			Caixa &prox = anel->caixas[(ws.id + 1) % anel->num_threads];
			{
				std::lock_guard<std::mutex> lock(prox.mtx);
				if(fitness < prox.fitness || (fitness == prox.fitness && cnt < prox.cnt))
				{
					prox.fitness = fitness;
					prox.cnt = cnt;
					copy_chars(prox.s, tmp1, m);
					for (int v = 0; v < nv; ++v) guarda(&prox.dist[v * L], d[v]);
				}
			}

			// recebe a solucao da thread anterior e a aceita pelo criterio de Metropolis
			Caixa &minha = anel->caixas[ws.id];
			{
				std::lock_guard<std::mutex> lock(minha.mtx);
				if(minha.fitness != std::numeric_limits<int>::max())
				{
					const bool nao_piora = minha.fitness < fitness || (minha.fitness == fitness && minha.cnt <= cnt);
					const int delta = std::max(1, minha.fitness - fitness);

					if(nao_piora || p(gen) < exp(-delta / T))
					{
						fitness = minha.fitness;
						cnt = minha.cnt;
						copy_chars(tmp1, minha.s, m);
						for (int v = 0; v < nv; ++v) d[v] = carrega(&minha.dist[v * L]);
						if (fitness < bestfit || (fitness == bestfit && cnt < bestcnt))
						{
							bestfit = fitness;
							bestcnt = cnt;
							copy_chars(s, tmp1, m);
						}
					}
					minha.fitness = std::numeric_limits<int>::max();
				}
			}

			if(bestfit <= lb) anel->otimo = true;
			if(anel->otimo) return bestfit;
		}

		T *= red;
	}

	return bestfit;
}

template <int NV>
int ILS::local_search_suave(Workspace &ws, char *s, double T0)
{
	constexpr int LF = L / 2; // floats por vetor

	const Config &cfg = *_config;
	char *tmp1 = ws.tmp1;
	const char *word = cfg.word;
	unsigned short *dist = ws.dist;
	float *peso = ws.peso;
	const unsigned short *w = cfg.w;
	const int columns = cfg.l;
	const int m = cfg.m;
	const int n = cfg.n;
	const int lb = cfg.lb;
	const int nv = NV > 0 ? NV : columns / L;
	const int nf = 2 * nv; // vetores de pesos
	auto& gen = ws.gen;
	auto& p = ws.p;
	auto& rnd_pos = ws.rnd_pos;
	auto& rnd_word = ws.rnd_word;
	Anel *const anel = ws.anel;

	// com NV fixo distancias e pesos ficam em variaveis locais; no caso geral usam os buffers do Workspace
	V reg_d[NV > 0 ? NV : 1];
	__m256 reg_pv[NV > 0 ? 2 * NV : 1];
	V *const d = NV > 0 ? reg_d : reinterpret_cast<V*>(ws.dist);
	__m256 *const pv = NV > 0 ? reg_pv : reinterpret_cast<__m256*>(ws.peso);

	copy_chars(tmp1, s, m);

	memset(dist, 0, columns * sizeof(unsigned short));
	for(int j = 0; j < m; ++j)
	{
		const unsigned short *row = &w[j * columns];
		const unsigned short c = static_cast<unsigned char>(s[j]);
		for(int i = 0; i < n; ++i) dist[i] += row[i] != c;
	}

	int fitness = *std::max_element(dist, dist + n);
	int bestfit = fitness;

	// sem colunas mutaveis so existe uma solucao possivel com caracteres das colunas
	if(bestfit <= lb || ws.mutaveis.empty()) return bestfit;

	const int *mutaveis = ws.mutaveis.data();

	const __m256 UM = _mm256_set1_ps(1.0f);

	const int MAX_ITERACOES = static_cast<int>(m * cte);

	for(double T = T0; T > TF_SUAVE; T *= red)
	{
		// crescimento geometrico de BETA_INICIAL a BETA_FINAL (em TF_SUAVE); na subida tardia beta fica em
		// BETA_INICIAL ate a fracao INICIO_SUBIDA do resfriamento
		const double feito = std::log(T / T0) / std::log(TF_SUAVE / T0); // 0 em T0, 1 em TF_SUAVE
		const double subida = ws.subida_tardia ? std::max(0.0, (feito - INICIO_SUBIDA) / (1 - INICIO_SUBIDA)) : feito;
		const double beta = BETA_INICIAL * std::pow(BETA_FINAL / BETA_INICIAL, subida);
		const float SOBE = static_cast<float>(std::exp(beta)), DESCE = static_cast<float>(std::exp(-beta));
		const __m256 VSOBE = _mm256_set1_ps(SOBE), VDESCE = _mm256_set1_ps(DESCE);

		// pesos relativos ao maximo atual, refeitos a cada temperatura: evita overflow,
		// erro acumulado e pesos presos em zero
		const int base = fitness;
		float total = 0;
		for(int i = 0; i < columns; ++i)
		{
			// lanes de preenchimento tem peso 0
			peso[i] = i < n ? static_cast<float>(std::exp(beta * (dist[i] - base))) : 0.0f;
			total += peso[i];
		}

		for(int v = 0; v < nv; ++v) d[v] = carrega(&dist[v * L]);
		for(int v = 0; v < nf; ++v) pv[v] = _mm256_load_ps(&peso[v * LF]);

		const double INV = 1.0 / (beta * T);

		for(int i = 0; i < MAX_ITERACOES; ++i)
		{
			const int pos = mutaveis[rnd_pos(gen)];
			const char from = tmp1[pos], to = word[pos * columns + rnd_word(gen)];

			if(from == to)
				continue;

			const unsigned short *row = &w[pos * columns];
			const __m256i FROM = _mm256_set1_epi32((unsigned char)from), TO = _mm256_set1_epi32((unsigned char)to);

			// as strings com from se afastam (+1) e as com to se aproximam (-1)
			__m256 vfrom = _mm256_setzero_ps(), vto = _mm256_setzero_ps();
			for(int v = 0; v < nf; ++v)
			{
				vfrom = _mm256_add_ps(vfrom, _mm256_and_ps(pv[v], mascara(row + v * LF, FROM)));
				vto = _mm256_add_ps(vto, _mm256_and_ps(pv[v], mascara(row + v * LF, TO)));
			}

			const float novo = total + soma(vfrom) * (SOBE - 1) - soma(vto) * (1 - DESCE);

			// Metropolis com delta = F(nova) - F(atual) = ln(novo / total) / beta
			if(novo > total && rejeita_piora(p(gen), total, novo, INV))
				continue;

			tmp1[pos] = to;

			__m256 vtotal = _mm256_setzero_ps();
			for(int v = 0; v < nf; ++v)
			{
				__m256 fator = _mm256_blendv_ps(UM, VSOBE, mascara(row + v * LF, FROM));
				fator = _mm256_blendv_ps(fator, VDESCE, mascara(row + v * LF, TO));
				pv[v] = _mm256_mul_ps(pv[v], fator);
				vtotal = _mm256_add_ps(vtotal, pv[v]);
			}
			total = soma(vtotal);

			const V FROM16 = set((unsigned char)from), TO16 = set((unsigned char)to);
			V maior = _mm256_setzero_si256();
			for(int v = 0; v < nv; ++v)
			{
				const V D = carrega(row + v * L);
				d[v] = _mm256_add_epi16(d[v], _mm256_sub_epi16(_mm256_cmpeq_epi16(TO16, D), _mm256_cmpeq_epi16(FROM16, D)));
				maior = _mm256_max_epu16(maior, d[v]);
			}

			alignas(ALIGNMENT) unsigned short lanes[L];
			guarda(lanes, maior);
			fitness = *std::max_element(lanes, lanes + L);

			if(fitness < bestfit)
			{
				bestfit = fitness;
				copy_chars(s, tmp1, m);
				if(bestfit <= lb) return bestfit; // otimo comprovado
			}
		}

		// dist e lido pelo anel e ao refazer os pesos na proxima temperatura
		for(int v = 0; v < nv; ++v) guarda(&dist[v * L], d[v]);

		// colaboracao no anel (somente na versao paralela): igual a local_search, mas comparando F.
		// cada thread esta em um beta e F so e comparavel com o mesmo beta: quem decide avalia as duas
		// solucoes com o seu, a partir das distancias
		if(anel)
		{
			const double energia = maximo_suave(dist, n, beta);

			Caixa &prox = anel->caixas[(ws.id + 1) % anel->num_threads];
			{
				std::lock_guard<std::mutex> lock(prox.mtx);
				if(prox.fitness == std::numeric_limits<int>::max() || energia < maximo_suave(prox.dist, n, beta))
				{
					prox.fitness = fitness;
					copy_chars(prox.s, tmp1, m);
					memcpy(prox.dist, dist, columns * sizeof(unsigned short));
				}
			}

			Caixa &minha = anel->caixas[ws.id];
			{
				std::lock_guard<std::mutex> lock(minha.mtx);
				if(minha.fitness != std::numeric_limits<int>::max())
				{
					const double delta = maximo_suave(minha.dist, n, beta) - energia;

					if(delta <= 0 || p(gen) < std::exp(-delta / T))
					{
						// os pesos sao refeitos no inicio da proxima temperatura
						fitness = minha.fitness;
						copy_chars(tmp1, minha.s, m);
						memcpy(dist, minha.dist, columns * sizeof(unsigned short));
						if(fitness < bestfit)
						{
							bestfit = fitness;
							copy_chars(s, tmp1, m);
						}
					}
					minha.fitness = std::numeric_limits<int>::max();
				}
			}

			if(bestfit <= lb) anel->otimo = true;
			if(anel->otimo) return bestfit;
		}
	}

	return bestfit;
}

int ILS::refina(Workspace &ws, char *s, int fitness)
{
	const Config &cfg = *_config;
	const int n = cfg.n;
	const int m = cfg.m;
	const int lb = cfg.lb;
	unsigned short *dist = ws.dist;

	if(fitness <= lb || cfg.mutaveis.empty()) return fitness;

	if(!ws.refino) ws.refino = std::make_unique<Refino>(cfg);

	Refino &ref = *ws.refino;
	const int passo = ref.passo;
	const int total = static_cast<int>(ref.mov.size());
	char *folga = ref.folga, *soma = ref.soma;

	for(int c = 0; c < static_cast<int>(cfg.mutaveis.size()); ++c) ref.monta(c, s);

	memset(dist, 0, cfg.l * sizeof(unsigned short));
	for(int j = 0; j < m; ++j)
	{
		const unsigned short *row = &cfg.w[j * cfg.l];
		const unsigned short c = static_cast<unsigned char>(s[j]);
		for(int i = 0; i < n; ++i) dist[i] += row[i] != c;
	}

	int cnt;

	// um par soma no maximo 2 a cada distancia: folgas abaixo de -3 nao fazem diferenca
	const auto atualiza_folga = [&]
	{
		fitness = *std::max_element(dist, dist + n);
		cnt = static_cast<int>(std::count(dist, dist + n, fitness));
		for(int i = 0; i < n; ++i) folga[i] = static_cast<char>(std::max(dist[i] - fitness, -3));
	};

	atualiza_folga();

	const V ZERO = _mm256_setzero_si256();
	long long pares = static_cast<long long>(PARES_REFINO) * m;

	// percorre os movimentos em circulo, a partir de um sorteado, ate uma volta completa sem melhora
	int a = std::uniform_int_distribution<int>(1, total - 1)(ws.gen);

	for(int sem_melhora = 0; sem_melhora < total - 1 && pares > 0 && fitness > lb; ++sem_melhora, a = a + 1 < total ? a + 1 : 1)
	{
		const char *va = ref.variacoes(a);

		// um dos dois movimentos precisa aproximar alguma string na maior distancia: exige que seja o primeiro
		int aproxima = 0;
		for(int v = 0; v < passo; v += ALIGNMENT)
		{
			const V F = carrega(&folga[v]), A = carrega(&va[v]);
			aproxima |= _mm256_movemask_epi8(_mm256_and_si256(_mm256_cmpeq_epi8(F, ZERO), A));
			guarda(&soma[v], _mm256_add_epi8(F, A));
		}

		if(!aproxima) continue;

		for(int b = 0; b < total && pares > 0; ++b, --pares)
		{
			const char *vb = ref.variacoes(b);
			int acima = 0, no_maximo = 0; // strings acima da maior distancia atual e exatamente nela

			for(int v = 0; v < passo; v += ALIGNMENT)
			{
				const V nova = _mm256_add_epi8(carrega(&soma[v]), carrega(&vb[v]));
				acima |= _mm256_movemask_epi8(_mm256_cmpgt_epi8(nova, ZERO));
				no_maximo += __builtin_popcount(static_cast<unsigned>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(nova, ZERO))));
			}

			if(acima || no_maximo >= cnt) continue;

			const Refino::Movimento ma = ref.mov[a], mb = ref.mov[b];

			if(ma.coluna == mb.coluna) continue;

			for(int i = 0; i < n; ++i) dist[i] += va[i] + vb[i];

			s[cfg.mutaveis[ma.coluna]] = ma.to;
			ref.monta(ma.coluna, s);

			if(b > 0)
			{
				s[cfg.mutaveis[mb.coluna]] = mb.to;
				ref.monta(mb.coluna, s);
			}

			atualiza_folga();
			sem_melhora = -1;
			break;
		}
	}

	return fitness;
}

int ILS::iterated_search(Workspace &ws)
{
	// solucao e tmp0 sao trocados durante o laco; o resultado final volta para ws.solucao
	char *solucao = ws.solucao;
	char *tmp0 = ws.tmp0;
	const int m = _config->m;
	const int lb = _config->lb;
	Anel *const anel = ws.anel;

	const bool suave = _tipo_busca == BuscaLocal::MaximoSuave;
	const double T_INICIAL = suave ? T0_SUAVE : -1.0 / std::log(P0_INICIAL);
	const double T_REINICIO = suave ? T0_SUAVE : -1.0 / std::log(P0_REINICIO);

	// o maximo suave ja termina em solucoes que o refino nao melhora, e com o anel o ganho nao e consistente
	const bool refinar = !suave && !anel;

	// especializa a busca local para o numero de vetores de distancias (ate 4 => n <= 64)
	int (ILS::*busca)(Workspace&, char*, double);
	switch(_config->l / L)
	{
		case 1:  busca = suave ? &ILS::local_search_suave<1> : &ILS::local_search<1>; break;
		case 2:  busca = suave ? &ILS::local_search_suave<2> : &ILS::local_search<2>; break;
		case 3:  busca = suave ? &ILS::local_search_suave<3> : &ILS::local_search<3>; break;
		case 4:  busca = suave ? &ILS::local_search_suave<4> : &ILS::local_search<4>; break;
		default: busca = suave ? &ILS::local_search_suave<0> : &ILS::local_search<0>; break;
	}

	int fitness = (this->*busca)(ws, solucao, T_INICIAL);
	if(refinar) fitness = refina(ws, solucao, fitness);

	int nivel = 1, vezes = 1;

	for(int k = 0; k < MAX_ITER && fitness > lb && !(anel && anel->otimo); )
	{
		copy_chars(tmp0, solucao, m);

		perturb(ws, tmp0, nivel);

		ws.subida_tardia = !ws.subida_tardia; // so usado pelo maximo suave

		int f = (this->*busca)(ws, tmp0, T_REINICIO);
		if(refinar) f = refina(ws, tmp0, f);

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

	if(anel && fitness <= lb) anel->otimo = true;

	if(solucao != ws.solucao) copy_chars(ws.solucao, solucao, m);

	ws.fitness = fitness;
	return fitness;
}

void ILS::report(int fitness, const char *solucao, double seconds)
{
	std::cout << "fitness = " << fitness << '\n';

	std::cout.precision(7);
	std::cout.setf(std::ios_base :: fixed);
	std::cout << "seconds = " << seconds << '\n';

	if(check(solucao) != fitness)
		std::cerr << "FITNESS INCONSISTENTE\n";
}

void ILS::run()
{
	const auto starting = std::chrono::steady_clock::now();

	// copia o gerador do Config: mesma sequencia aleatoria da versao sem Workspace
	Workspace ws(*_config, _config->gen);

	_config->initial_solution(ws.solucao, ws.gen);

	const int fitness = iterated_search(ws);

	const auto ending = std::chrono::steady_clock::now();

	report(fitness, ws.solucao, std::chrono::duration<double>(ending - starting).count());
}

void ILS::run_parallel(int num_threads)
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
		threads.emplace_back([this, &w = *ws[i]] { iterated_search(w); });

	for(auto &t : threads) t.join();

	int best = 0;
	for(int i = 1; i < num_threads; ++i)
		if(ws[i]->fitness < ws[best]->fitness) best = i;

	const auto ending = std::chrono::steady_clock::now();

	report(ws[best]->fitness, ws[best]->solucao, std::chrono::duration<double>(ending - starting).count());
}

void ILS::perturb(Workspace &ws, char *s, int nivel)
{
	auto& pos = ws.mutaveis;
	auto& gen = ws.gen;
	auto& rnd_word = ws.rnd_word;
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
