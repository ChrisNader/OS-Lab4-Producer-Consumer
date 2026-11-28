CXX = g++
CXXFLAGS = -Wall -O2 -std=c++11
LDFLAGS = -lrt -lpthread

all: producer consumer

producer: producer.cpp
	$(CXX) $(CXXFLAGS) -o producer producer.cpp $(LDFLAGS)

consumer: consumer.cpp
	$(CXX) $(CXXFLAGS) -o consumer consumer.cpp $(LDFLAGS)

clean:
	rm -f producer consumer
	rm -f /dev/shm/commodity_shm /dev/shm/sem.sem_mutex /dev/shm/sem.sem_empty /dev/shm/sem.sem_full

.PHONY: all clean