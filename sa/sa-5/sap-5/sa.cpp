#include "simulated_annealing.h"

#include <string>
#include <random>
#include <iostream>

class SAConfig: public csp::Config
{
public:
	SAConfig(const char *filename);
	~SAConfig() override;

protected:
	void initial_solution(std::string& solucao, std::mt19937 &gen) override;
};

SAConfig::SAConfig(const char *filename)
	: csp::Config(filename)
{

}

SAConfig::~SAConfig()
{

}

void SAConfig::initial_solution(std::string& solucao, std::mt19937 &gen)
{
	for(int i = 0; i < m; ++i)
	{
		auto& col = word_t[i];
		solucao[i] = col[rnd_word(gen)];
	}
}

int main(int argc, char* argv[])
{
	std::ios_base::sync_with_stdio(false);

	if(argc < 2)
	{
		std::cerr << "use: ./sa <filename> [threads]\n";
		return 1;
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
			std::cerr << "numero de threads invalido: " << argv[2] << '\n';
			return 1;
		}
	}

	auto config = std::make_unique<SAConfig>(argv[1]);

	csp::SimulatedAnnealing sa(std::move(config), csp::Criterio::MaximoSuave);

	sa.run_parallel(num_threads);

	return 0;
}
