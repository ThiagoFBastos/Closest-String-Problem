
CXX = g++
CXXFLAGS = -I.. -std=c++17 -O3

all: ils

ils: ils.o heuristic.o
	$(CXX) -o ils ils.o heuristic.o

ils.o: ils.cpp ../heuristic.h
	$(CXX) $(CXXFLAGS) -c ils.cpp -o ils.o

heuristic.o: ../heuristic.cpp ../heuristic.h
	$(CXX) $(CXXFLAGS) -funroll-loops -march=native -mtune=native -c ../heuristic.cpp -o heuristic.o

clean:
	rm -f ils *.o
