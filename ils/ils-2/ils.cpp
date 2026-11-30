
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
	void initial_solution() override;
};

ILSConfig::ILSConfig(const char *filename)
	: Config(filename)
{

}

ILSConfig::~ILSConfig() = default;

void ILSConfig::initial_solution()
{
	constexpr int ALPHA = 128;
	std::array<int, ALPHA> frequency;
	std::vector<char> characters;
	std::mt19937 rng(std::chrono::steady_clock::now().time_since_epoch().count());

	for(int j = 0; j < m; ++j)
	{
		frequency.fill(0);
		characters.clear();

		int maxn = 0;

		for(int i = 0; i < n; ++i)
		{
			const char *row = &word[l * j];
			maxn = std::max(maxn, ++frequency[row[i]]);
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

	csp::ILS ils(std::move(config));

	ils.run();

	return 0;
}