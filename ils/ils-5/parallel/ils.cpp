#include <iostream>
#include <memory>
#include <random>
#include <string>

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
	for(int i = 0; i < m; ++i)
	{
		const char *col = &word[i * l];
		solucao[i] = col[rnd_word(gen)];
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
