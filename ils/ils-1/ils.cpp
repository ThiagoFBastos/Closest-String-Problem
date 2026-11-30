#include <iostream>
#include <memory>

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
	for(int i = 0; i < m; ++i) 
	{
		const char *row = &word[i * l];
		solucao[i] = row[rnd_word(gen)];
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
