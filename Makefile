CXX := g++
CXXFLAGS := -std=c++17 -Wall -Wextra -Werror -pthread

.PHONY: all clean

all: echo-client echo-server

echo-client: echo-client.cpp
	$(CXX) $(CXXFLAGS) -o $@ $<

echo-server: echo-server.cpp
	$(CXX) $(CXXFLAGS) -o $@ $<

clean:
	rm -f echo-client echo-server
