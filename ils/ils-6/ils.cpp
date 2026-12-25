
#include <iostream>
#include <memory>
#include <array>
#include <random>
#include <vector>
#include <algorithm>
#include <chrono>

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
	constexpr int ALPHA = 128;
	std::array<int, ALPHA> frequency;
	std::vector<char> characters;
	std::mt19937 rng(gen());

	for(int j = 0; j < m; ++j)
	{
		frequency.fill(0);
		characters.clear();

		int maxn = 0;
		const char *col = &word[l * j];

		for(int i = 0; i < n; ++i)
		{
			const unsigned char c = static_cast<unsigned char>(col[i]);
			if(c >= ALPHA) continue; // fora do ASCII: nunca e escolhido
			maxn = std::max(maxn, ++frequency[c]);
		}

		for(int i = 0; i < ALPHA; ++i)
		{
			if(frequency[i] == maxn)
				characters.push_back(static_cast<char>(i));
		}

		std::uniform_int_distribution<int> uid(0, static_cast<int>(characters.size()) - 1);
		solucao[j] = characters[uid(rng)];
	}
}

int main(int argc, char* argv[]) 
{
	std::ios_base::sync_with_stdio(false);

	if(argc < 2) 
	{
		std::cerr << "usage: ./ils <filename>" << std::endl;
		return 0;
	}
	
	auto config = std::make_unique<ILSConfig>(argv[1]);

	csp::ILS ils(std::move(config), csp::BuscaLocal::MaximoSuave);

	ils.run();

	return 0;
}