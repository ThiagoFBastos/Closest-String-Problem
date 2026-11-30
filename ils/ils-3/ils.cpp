
#include <iostream>
#include <memory>
#include <array>
#include <random>
#include <vector>
#include <algorithm>
#include <numeric>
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
	const int fatia = m / n;
	int resto = m % n;

	std::mt19937 rng(std::chrono::steady_clock::now().time_since_epoch().count());
	std::vector<int> p(m);

	std::iota(p.begin(), p.end(), 0);
	std::shuffle(p.begin(), p.end(), rng);

	for(int i = 0, k = 0; i < n; ++i)
	{
		const int q = fatia + (resto > 0);
		const char *row = &word[k * l];

		for(int j = 0; j < q; ++j, ++k) solucao[k] = row[rnd_word(gen)];
		resto = std::max(0, resto - 1);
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
