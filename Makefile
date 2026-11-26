CXX      = g++
CXXFLAGS = -O2 -std=c++17 -Wall -Wextra -pthread
BAGIMLILIK = izleyici.hpp matris.hpp simulasyon.hpp protokol.hpp

all: sunucu sensor

sunucu: sunucu.cpp $(BAGIMLILIK)
	$(CXX) $(CXXFLAGS) -o $@ sunucu.cpp

sensor: sensor.cpp $(BAGIMLILIK)
	$(CXX) $(CXXFLAGS) -o $@ sensor.cpp

temizle:
	rm -rf sunucu sensor cikti

.PHONY: all temizle
