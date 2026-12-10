#include <string>
#include <vector>
#include <random>
#include <memory>

namespace csp
{

inline constexpr double zero = 1e-3;
inline constexpr double red = 0.99;
inline constexpr double TMAX = 500;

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
    std::vector<int> dist;
    std::string solucao;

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

private:

    void report(int fitness, std::string& solucao, double seconds);

    int check(std::string& s);

    std::unique_ptr<Config> _config;
};

}