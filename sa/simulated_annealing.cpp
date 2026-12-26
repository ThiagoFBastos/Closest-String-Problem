#include "simulated_annealing.h"

#include <algorithm>
#include <atomic>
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

#ifdef __AVX2__
#include <immintrin.h>
#endif

namespace csp
{

namespace
{

// n elementos zerados e alinhados em ALIGNMENT
template <typename T>
Alinhado<T> aloca(std::size_t n)
{
    void *ptr = nullptr;
    if(posix_memalign(&ptr, ALIGNMENT, n * sizeof(T)) != 0)
    {
        std::cerr << "falha ao alocar memoria\n";
        std::exit(EXIT_FAILURE);
    }
    std::memset(ptr, 0, n * sizeof(T));
    return Alinhado<T>(static_cast<T*>(ptr));
}

}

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
    std::atomic<bool> otimo{false}; // alguma thread atingiu o limite inferior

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

    rnd_pos = std::uniform_int_distribution<int>(0, std::max(0, static_cast<int>(mutaveis.size()) - 1));
    rnd_word = std::uniform_int_distribution<int>(0, n - 1);

	fs.close();

    prepara();
}

void Config::prepara()
{
    // as distancias sao guardadas em 16 bits
    if(m >= 65535)
    {
        std::cerr << "m grande demais para distancias de 16 bits\n";
        std::exit(EXIT_FAILURE);
    }

    l = n + (L - n % L) % L;
    w = aloca<unsigned short>(static_cast<std::size_t>(l) * m);

    for(int j = 0; j < m; ++j)
        for(int i = 0; i < n; ++i)
            w[static_cast<std::size_t>(j) * l + i] = static_cast<unsigned char>(word_t[j][i]);

    // para quaisquer i, j vale d(S_i, S_j) <= d(S_i, T) + d(T, S_j)
    lb = 0;
    std::vector<unsigned short> dist(l);

    for(int i = 0; i < n; ++i)
    {
        std::fill(dist.begin(), dist.end(), 0);

        for(int j = 0; j < m; ++j)
        {
            const unsigned short *row = &w[static_cast<std::size_t>(j) * l];
            const unsigned short c = row[i];
            for(int k = 0; k < l; ++k) dist[k] += row[k] != c;
        }

        // as posicoes de n a l - 1 sao preenchimento
        for(int k = i + 1; k < n; ++k) lb = std::max(lb, (dist[k] + 1) / 2);
    }
}

SimulatedAnnealing::SimulatedAnnealing(std::unique_ptr<Config> cfg, Criterio criterio)
    : _config(std::move(cfg))
    , _criterio(criterio)
{

}

void SimulatedAnnealing::run()
{
    const auto starting = std::chrono::steady_clock::now();

    // copia o gerador do Config: mesma sequencia aleatoria da versao sem Workspace
    Workspace ws(*_config, _config->gen);

    _config->initial_solution(ws.solucao, ws.gen);

    const int fitness = busca(ws);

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
        threads.emplace_back([this, &w = *ws[i]] { busca(w); });

    for(auto &t : threads) t.join();

    int best = 0;
    for(int i = 1; i < num_threads; ++i)
        if(ws[i]->fitness < ws[best]->fitness) best = i;

    const auto ending = std::chrono::steady_clock::now();

    report(ws[best]->fitness, ws[best]->solucao, std::chrono::duration<double>(ending - starting).count());
}

int SimulatedAnnealing::busca(Workspace &ws)
{
    ws.fitness = _criterio == Criterio::MaximoSuave ? busca_suave(ws) : busca_maximo(ws);

    // as demais threads param na proxima troca
    if(ws.anel && ws.fitness <= _config->lb) ws.anel->otimo = true;

    return ws.fitness;
}

// distancias da solucao corrente usadas por anneal. um movimento troca from por to na posicao pos:
// avalia devolve a maior distancia depois dele e aplica efetiva o ultimo movimento avaliado
#ifdef __AVX2__

namespace
{

using V = __m256i;

inline V carrega(const void *ptr) { return _mm256_load_si256(static_cast<const V*>(ptr)); }

inline void guarda(void *ptr, V v) { _mm256_store_si256(static_cast<V*>(ptr), v); }

inline V set(int x) { return _mm256_set1_epi16(static_cast<short>(x)); }

// NV = numero de vetores de L distancias (l / L); NV = 0 => tamanho definido em tempo de execucao
template <int NV>
class DistanciasAVX2
{
public:
    DistanciasAVX2(const Config &cfg, const std::vector<int> &dist)
        : w(cfg.w.get())
        , l(cfg.l)
        , nv(NV > 0 ? NV : cfg.l / L)
        , buf(aloca<unsigned short>(cfg.l))
        , buf_nova(NV > 0 ? nullptr : aloca<unsigned short>(cfg.l))
    {
        recebe(dist);
    }

    // cada distancia muda no maximo +-1, logo o novo maximo e fitness+1, fitness ou fitness-1.
    // as lanes de preenchimento tem distancia 0 e nao interferem, pois fitness >= 1 durante a busca
    int avalia(int pos, char from, char to, int fitness)
    {
        const int cnt = NV > 0 ? NV : nv;
        const unsigned short *row = &w[static_cast<std::size_t>(pos) * l];
        const V FROM = set((unsigned char)from), TO = set((unsigned char)to);
        const V UP = set(fitness + 1), EQ = set(fitness);
        const V *d = atual();
        V *nd = nova();
        V up = _mm256_setzero_si256(), eq = _mm256_setzero_si256();

        for(int v = 0; v < cnt; ++v)
        {
            const V D = carrega(row + v * L);
            const V x = _mm256_add_epi16(d[v], _mm256_sub_epi16(_mm256_cmpeq_epi16(TO, D), _mm256_cmpeq_epi16(FROM, D)));
            nd[v] = x;
            up = _mm256_or_si256(up, _mm256_cmpeq_epi16(x, UP));
            eq = _mm256_or_si256(eq, _mm256_cmpeq_epi16(x, EQ));
        }

        if(!_mm256_testz_si256(up, up)) return fitness + 1;
        return _mm256_testz_si256(eq, eq) ? fitness - 1 : fitness;
    }

    void aplica(int, char, char)
    {
        const int cnt = NV > 0 ? NV : nv;
        for(int v = 0; v < cnt; ++v) atual()[v] = nova()[v];
    }

    // copia as distancias para dest (n elementos)
    void envia(std::vector<int> &dest)
    {
        for(int v = 0; v < nv; ++v) guarda(&buf[v * L], atual()[v]);
        std::copy(buf.get(), buf.get() + dest.size(), dest.begin());
    }

    // substitui as distancias pelas de orig (n elementos)
    void recebe(const std::vector<int> &orig)
    {
        std::copy(orig.begin(), orig.end(), buf.get());
        for(int v = 0; v < nv; ++v) atual()[v] = carrega(&buf[v * L]);
    }

private:
    // com NV fixo as distancias ficam em registradores; no caso geral usam os buffers
    V* atual() { return NV > 0 ? reg_d : reinterpret_cast<V*>(buf.get()); }
    V* nova() { return NV > 0 ? reg_nd : reinterpret_cast<V*>(buf_nova.get()); }

    const unsigned short *w;
    int l, nv;
    V reg_d[NV > 0 ? NV : 1], reg_nd[NV > 0 ? NV : 1];
    Alinhado<unsigned short> buf, buf_nova;
};

}

#else

namespace
{

class DistanciasEscalar
{
public:
    DistanciasEscalar(const Config &cfg, const std::vector<int> &dist)
        : word_t(cfg.word_t)
        , n(cfg.n)
        , d(dist)
    {

    }

    int avalia(int pos, char from, char to, int) const
    {
        const auto& col = word_t[pos];
        int fit {};
        for(int i = 0; i < n; ++i)
            fit = std::max(fit, d[i] + (col[i] == from) - (col[i] == to));
        return fit;
    }

    void aplica(int pos, char from, char to)
    {
        const auto& col = word_t[pos];
        for(int i = 0; i < n; ++i)
            d[i] += (col[i] == from) - (col[i] == to);
    }

    // copia as distancias para dest (n elementos)
    void envia(std::vector<int> &dest) const { std::copy(d.begin(), d.end(), dest.begin()); }

    // substitui as distancias pelas de orig (n elementos)
    void recebe(const std::vector<int> &orig) { std::copy(orig.begin(), orig.end(), d.begin()); }

private:
    const std::vector<std::string> &word_t;
    int n;
    std::vector<int> d;
};

}

#endif

template <typename Distancias>
int SimulatedAnnealing::anneal(Workspace &ws)
{
    const int n = _config->n;
    const int m = _config->m;
    const int lb = _config->lb;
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

    // sem colunas mutaveis so existe uma solucao possivel com caracteres das colunas
    if(bestfit <= lb || mutaveis.empty()) return bestfit;

    Distancias distancias(*_config, dist);

	while(T > zero)
    {
        const double THRESHOLD = exp(-1.0 / T);

		for(int i = 0; i < m; ++i)
        {
            const int pos = mutaveis[rnd_pos(gen)];
            const int idx = rnd_word(gen);

			const char from = candidato[pos], to = word_t[pos][idx];

            if(from == to)
                continue;

			const int fit = distancias.avalia(pos, from, to, fitness);
			const int delta = fit - fitness;
				
			if(delta <= 0 || p(gen) < THRESHOLD)
            {
				candidato[pos] = to;
				fitness = fit;

				if(fit < bestfit)
                {
					bestfit = fit;
					std::copy(candidato.begin(), candidato.end(), solucao.begin());
					if(bestfit <= lb) return bestfit; // otimo comprovado
				}

				distancias.aplica(pos, from, to);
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
                    distancias.envia(prox.dist);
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
                        distancias.recebe(minha.dist);
                        if(fitness < bestfit)
                        {
                            bestfit = fitness;
                            std::copy(candidato.begin(), candidato.end(), solucao.begin());
                        }
                    }
                    minha.fitness = std::numeric_limits<int>::max();
                }
            }

            if(bestfit <= lb || anel->otimo) return bestfit;
        }

		T *= red;
	}

    return bestfit;
}

#ifdef __AVX2__

int SimulatedAnnealing::busca_maximo(Workspace &ws)
{
    // especializa para o numero de vetores de distancias (ate 4 => n <= 64)
    switch(_config->l / L)
    {
        case 1:  return anneal<DistanciasAVX2<1>>(ws);
        case 2:  return anneal<DistanciasAVX2<2>>(ws);
        case 3:  return anneal<DistanciasAVX2<3>>(ws);
        case 4:  return anneal<DistanciasAVX2<4>>(ws);
        default: return anneal<DistanciasAVX2<0>>(ws);
    }
}

namespace
{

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
template <typename T>
double maximo_suave(const T *dist, int n, double beta)
{
    const int maior = *std::max_element(dist, dist + n);
    double total = 0;
    for(int i = 0; i < n; ++i) total += std::exp(beta * (dist[i] - maior));
    return maior + std::log(total) / beta;
}

}

template <int NV>
int SimulatedAnnealing::anneal_suave(Workspace &ws)
{
    constexpr int LF = L / 2; // floats por vetor

    const int n = _config->n;
    const int m = _config->m;
    const int l = _config->l;
    const int lb = _config->lb;
    const int nv = NV > 0 ? NV : l / L;
    const int nf = 2 * nv; // vetores de pesos
    const unsigned short *w = _config->w.get();
    const auto& word_t = _config->word_t;
    const auto& mutaveis = _config->mutaveis;
    auto& solucao = ws.solucao;
    auto& candidato = ws.candidato;
    auto& rnd_pos = ws.rnd_pos;
    auto& rnd_word = ws.rnd_word;
    auto& p = ws.p;
    auto& gen = ws.gen;
    Anel *const anel = ws.anel;

    const auto dist = aloca<unsigned short>(l);
    const auto peso = aloca<float>(l); // exp(beta * (dist - base)) de cada string

    // com NV fixo distancias e pesos ficam em variaveis locais; no caso geral usam os buffers acima
    V reg_d[NV > 0 ? NV : 1];
    __m256 reg_pv[NV > 0 ? 2 * NV : 1];
    V *const d = NV > 0 ? reg_d : reinterpret_cast<V*>(dist.get());
    __m256 *const pv = NV > 0 ? reg_pv : reinterpret_cast<__m256*>(peso.get());

    candidato = solucao;

    for(int j = 0; j < m; ++j)
        for(int i = 0; i < n; ++i)
            dist[i] += word_t[j][i] != candidato[j];

    int fitness = *std::max_element(dist.get(), dist.get() + n);
    int bestfit = fitness;

    // sem colunas mutaveis so existe uma solucao possivel com caracteres das colunas
    if(bestfit <= lb || mutaveis.empty()) return bestfit;

    const __m256 UM = _mm256_set1_ps(1.0f);

    for(double T = T0_SUAVE; T > TF_SUAVE; T *= red)
    {
        // crescimento geometrico de BETA_INICIAL (em T0_SUAVE) a BETA_FINAL (em TF_SUAVE)
        const double feito = std::log(T / T0_SUAVE) / std::log(TF_SUAVE / T0_SUAVE);
        const double beta = BETA_INICIAL * std::pow(BETA_FINAL / BETA_INICIAL, feito);
        const float SOBE = static_cast<float>(std::exp(beta)), DESCE = static_cast<float>(std::exp(-beta));
        const __m256 VSOBE = _mm256_set1_ps(SOBE), VDESCE = _mm256_set1_ps(DESCE);

        // pesos relativos ao maximo atual, refeitos a cada temperatura: evita overflow,
        // erro acumulado e pesos presos em zero
        const int base = fitness;
        float total = 0;
        for(int i = 0; i < l; ++i)
        {
            // lanes de preenchimento tem peso 0
            peso[i] = i < n ? static_cast<float>(std::exp(beta * (dist[i] - base))) : 0.0f;
            total += peso[i];
        }

        for(int v = 0; v < nv; ++v) d[v] = carrega(&dist[v * L]);
        for(int v = 0; v < nf; ++v) pv[v] = _mm256_load_ps(&peso[v * LF]);

        const double INV = 1.0 / (beta * T);

        for(int i = 0; i < VEZES_M * m; ++i)
        {
            const int pos = mutaveis[rnd_pos(gen)];
            const int idx = rnd_word(gen);
            const char from = candidato[pos], to = word_t[pos][idx];

            if(from == to)
                continue;

            const unsigned short *row = &w[static_cast<std::size_t>(pos) * l];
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

            candidato[pos] = to;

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
                std::copy(candidato.begin(), candidato.end(), solucao.begin());
                if(bestfit <= lb) return bestfit; // otimo comprovado
            }
        }

        // dist e lido pelo anel e ao refazer os pesos na proxima temperatura
        for(int v = 0; v < nv; ++v) guarda(&dist[v * L], d[v]);

        // colaboracao no anel (somente na versao paralela): igual a anneal, mas comparando F.
        // cada thread pode estar em um beta e F so e comparavel com o mesmo beta: quem decide avalia as duas
        // solucoes com o seu, a partir das distancias
        if(anel)
        {
            const double energia = maximo_suave(dist.get(), n, beta);

            Caixa &prox = anel->caixas[(ws.id + 1) % anel->num_threads];
            {
                std::lock_guard<std::mutex> lock(prox.mtx);
                if(prox.fitness == std::numeric_limits<int>::max() || energia < maximo_suave(prox.dist.data(), n, beta))
                {
                    prox.fitness = fitness;
                    std::copy(candidato.begin(), candidato.end(), prox.s.begin());
                    std::copy(dist.get(), dist.get() + n, prox.dist.begin());
                }
            }

            Caixa &minha = anel->caixas[ws.id];
            {
                std::lock_guard<std::mutex> lock(minha.mtx);
                if(minha.fitness != std::numeric_limits<int>::max())
                {
                    const double delta = maximo_suave(minha.dist.data(), n, beta) - energia;

                    if(delta <= 0 || p(gen) < std::exp(-delta / T))
                    {
                        // os pesos sao refeitos no inicio da proxima temperatura
                        fitness = minha.fitness;
                        std::copy(minha.s.begin(), minha.s.end(), candidato.begin());
                        std::copy(minha.dist.begin(), minha.dist.end(), dist.get());
                        if(fitness < bestfit)
                        {
                            bestfit = fitness;
                            std::copy(candidato.begin(), candidato.end(), solucao.begin());
                        }
                    }
                    minha.fitness = std::numeric_limits<int>::max();
                }
            }

            if(bestfit <= lb || anel->otimo) return bestfit;
        }
    }

    return bestfit;
}

int SimulatedAnnealing::busca_suave(Workspace &ws)
{
    // especializa para o numero de vetores de distancias (ate 4 => n <= 64)
    switch(_config->l / L)
    {
        case 1:  return anneal_suave<1>(ws);
        case 2:  return anneal_suave<2>(ws);
        case 3:  return anneal_suave<3>(ws);
        case 4:  return anneal_suave<4>(ws);
        default: return anneal_suave<0>(ws);
    }
}

#else

int SimulatedAnnealing::busca_maximo(Workspace &ws)
{
    return anneal<DistanciasEscalar>(ws);
}

int SimulatedAnnealing::busca_suave(Workspace &)
{
    std::cerr << "o SA 5 a 8 precisa de um processador com AVX2\n";
    std::exit(EXIT_FAILURE);
}

#endif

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