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
		std::cerr << "use: ./sa <filename>\n";
		return 1;
	}

	auto config = std::make_unique<SAConfig>(argv[1]);

	csp::SimulatedAnnealing sa(std::move(config), csp::Criterio::MaximoSuave);

	sa.run();

	return 0;
}
