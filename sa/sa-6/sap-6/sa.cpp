#include "simulated_annealing.h"

#include <string>
#include <array>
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
	constexpr int ASCII = 128;
	std::array<int, ASCII> frequency;
	std::vector<char> characters;

	for(int j = 0; j < m; ++j)
	{
		int max_frequency = 0;

		frequency.fill(0);
		characters.clear();

		for(int i = 0; i < n; ++i)
			max_frequency = std::max(max_frequency, ++frequency[word_t[j][i]]);

		for(int i = 0; i < ASCII; ++i)
		{
			if(frequency[i] == max_frequency)
				characters.push_back(static_cast<char>(i));
		}

		std::uniform_int_distribution<int> p(0, characters.size() - 1);

		const int idx = p(gen);

		solucao[j] = characters[idx];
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
