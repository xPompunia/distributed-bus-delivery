CXX     = mpicxx
CXXFLAGS = -Wall -Wextra -std=c++17 -pthread -Iinclude -g

SRCS = src/main.cpp src/state.cpp src/queue.cpp
OBJS = $(SRCS:.cpp=.o)
BIN  = bus_sim

# Default parameters for running on the lab network
HOSTS ?= lab-net-19,lab-net-20
NP ?= 7

.PHONY: all clean run run-labnet

all: $(BIN)

$(BIN): $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^

src/%.o: src/%.cpp
	$(CXX) $(CXXFLAGS) -c -o $@ $<

run: $(BIN)
	mpirun -np 4 ./$(BIN)

run-labnet: $(BIN)
	mpirun -H $(HOSTS) --oversubscribe -np $(NP) ./$(BIN)

clean:
	rm -f $(OBJS) $(BIN)
