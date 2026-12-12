
CXX = g++
CXXFLAGS = -I../.. -std=c++17 -O3 -pthread

all: sa

sa: sa.o simulated_annealing.o
	$(CXX) -pthread -o sa sa.o simulated_annealing.o

sa.o: sa.cpp ../../simulated_annealing.h
	$(CXX) $(CXXFLAGS) -c sa.cpp -o sa.o

simulated_annealing.o: ../../simulated_annealing.cpp ../../simulated_annealing.h
	$(CXX) $(CXXFLAGS) -funroll-loops -march=native -mtune=native -c ../../simulated_annealing.cpp -o simulated_annealing.o

clean:
	rm -f sa *.o
