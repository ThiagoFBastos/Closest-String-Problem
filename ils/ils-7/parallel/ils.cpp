#include <iostream>
#include <memory>
#include <random>
#include <string>
#include <numeric>
#include <algorithm>

#include "heuristic.h"

class ILSConfig: public csp::Config
{
public:
	ILSConfig(const char *filename);
	~ILSConfig() override;

protected:
	void initial_solution(char *solucao, std::mt19937 &gen) override;
};

ILSConfig::ILSConfig(const char *filename)
	: Config(filename)
{

}

ILSConfig::~ILSConfig() = default;

void ILSConfig::initial_solution(char *solucao, std::mt19937 &gen)
{
	const int fatia = m / n;
	int resto = m % n;

	std::mt19937 rng(gen());
	std::vector<int> p(m);

	std::iota(p.begin(), p.end(), 0);
	std::shuffle(p.begin(), p.end(), rng);

	// as posicoes embaralhadas sao divididas em n fatias; a fatia i recebe os caracteres da string i
	for(int i = 0, k = 0; i < n; ++i)
	{
		const int q = fatia + (resto > 0);

		for(int j = 0; j < q; ++j, ++k) solucao[p[k]] = word[p[k] * l + i];
		resto = std::max(0, resto - 1);
	}
}

int main(int argc, char* argv[]) 
{
	std::ios_base::sync_with_stdio(false);

	if(argc < 2) 
	{
		std::cerr << "usage: ./ils <filename> [threads]" << std::endl;
		return 0;
	}

	int num_threads = csp::NUM_THREADS;

	if(argc >= 3)
	{
		try
		{
			std::size_t lidos = 0;
			num_threads = std::stoi(argv[2], &lidos);
			if(argv[2][lidos] != '\0') num_threads = 0;
		}
		catch(const std::exception&)
		{
			num_threads = 0;
		}

		if(num_threads < 1)
		{
			std::cerr << "numero de threads invalido: " << argv[2] << std::endl;
			return 1;
		}
	}
	
	auto config = std::make_unique<ILSConfig>(argv[1]);

	csp::ILS ils(std::move(config), csp::BuscaLocal::MaximoSuave);

	ils.run_parallel(num_threads);

	return 0;
}
