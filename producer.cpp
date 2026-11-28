#include <iostream>
#include <iomanip>
#include <random>
#include <string>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <ctime>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <semaphore.h>
#include <csignal>

#define SHM_NAME "/commodity_shm"
#define SEM_MUTEX "/sem_mutex"
#define SEM_EMPTY "/sem_empty"
#define SEM_FULL  "/sem_full"

struct BufferItem {
    char name[11];
    double price;
};

struct SharedBuffer {
    int in;
    int out;
    int size;
    BufferItem items[];
};

void log_message(const char* commodity, const std::string& msg) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm_info;
    localtime_r(&ts.tv_sec, &tm_info);

    char time_buf[64];
    strftime(time_buf, sizeof(time_buf), "%m/%d/%Y %H:%M:%S", &tm_info);
    long ms = ts.tv_nsec / 1000000;

    fprintf(stderr, "[%s.%03ld] %s: %s\n", time_buf, ms, commodity, msg.c_str());
}

int main(int argc, char* argv[]) {
    if (argc != 6) {
        fprintf(stderr, "Usage: %s <COMMODITY> <MEAN> <STDDEV> <SLEEP_MS> <BUFFER_SIZE>\n", argv[0]);
        return 1;
    }

    char commodity[11];
    strncpy(commodity, argv[1], 10);
    commodity[10] = '\0';

    double mean = atof(argv[2]);
    double stddev = atof(argv[3]);
    int sleep_ms = atoi(argv[4]);
    int buffer_size = atoi(argv[5]);

    if (buffer_size <= 0 || sleep_ms < 0) {
        fprintf(stderr, "Error: Invalid buffer size or sleep interval.\n");
        return 1;
    }

    size_t shm_size = sizeof(SharedBuffer) + buffer_size * sizeof(BufferItem);

    // Open or create shared memory
    int shm_fd = shm_open(SHM_NAME, O_CREAT | O_RDWR, 0666);
    if (shm_fd == -1) {
        perror("shm_open");
        return 1;
    }

    struct stat shm_stat;
    fstat(shm_fd, &shm_stat);
    bool is_new = (shm_stat.st_size == 0);

    if (is_new) {
        if (ftruncate(shm_fd, shm_size) == -1) {
            perror("ftruncate");
            return 1;
        }
    }

    SharedBuffer* shared_buf = (SharedBuffer*)mmap(NULL, shm_size, PROT_READ | PROT_WRITE, MAP_SHARED, shm_fd, 0);
    if (shared_buf == MAP_FAILED) {
        perror("mmap");
        return 1;
    }

    if (is_new) {
        shared_buf->in = 0;
        shared_buf->out = 0;
        shared_buf->size = buffer_size;
    }

    // Open or create POSIX named semaphores
    sem_t* mutex = sem_open(SEM_MUTEX, O_CREAT, 0666, 1);
    sem_t* empty = sem_open(SEM_EMPTY, O_CREAT, 0666, buffer_size);
    sem_t* full  = sem_open(SEM_FULL,  O_CREAT, 0666, 0);

    if (mutex == SEM_FAILED || empty == SEM_FAILED || full == SEM_FAILED) {
        perror("sem_open");
        return 1;
    }

    // Normal distribution generator
    std::random_device rd;
    std::mt19937 gen(rd());
    std::normal_distribution<double> dist(mean, stddev);

    char msg_buf[128];

    while (true) {
        double price = dist(gen);
        if (price < 0.0) price = 0.0;

        snprintf(msg_buf, sizeof(msg_buf), "generating a new value %.2f", price);
        log_message(commodity, msg_buf);

        // Wait on empty BEFORE mutex to prevent deadlock
        sem_wait(empty);

        log_message(commodity, "trying to get mutex on shared buffer");
        sem_wait(mutex);

        snprintf(msg_buf, sizeof(msg_buf), "placing %.2f on shared buffer", price);
        log_message(commodity, msg_buf);

        strncpy(shared_buf->items[shared_buf->in].name, commodity, 10);
        shared_buf->items[shared_buf->in].name[10] = '\0';
        shared_buf->items[shared_buf->in].price = price;
        shared_buf->in = (shared_buf->in + 1) % shared_buf->size;

        sem_post(mutex);
        sem_post(full);

        snprintf(msg_buf, sizeof(msg_buf), "sleeping for %d ms", sleep_ms);
        log_message(commodity, msg_buf);
        usleep(sleep_ms * 1000);
    }

    return 0;
}