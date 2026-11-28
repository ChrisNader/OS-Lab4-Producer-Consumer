#include <iostream>
#include <iomanip>
#include <vector>
#include <string>
#include <map>
#include <deque>
#include <cstring>
#include <cstdlib>
#include <cstdio>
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

// ANSI Color Codes
#define RESET   "\033[0m"
#define GREEN   "\033[32m"
#define RED     "\033[31m"
#define CYAN    "\033[36m"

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

struct CommodityStats {
    double current_price = 0.0;
    double prev_price = 0.0;
    double avg_price = 0.0;
    double prev_avg_price = 0.0;
    int price_trend = 0; // 1 = up, -1 = down, 0 = unchanged
    int avg_trend = 0;   // 1 = up, -1 = down, 0 = unchanged
    std::deque<double> history;
};

const std::vector<std::string> COMMODITIES = {
    "ALUMINIUM",
    "COPPER",
    "COTTON",
    "CRUDEOIL",
    "GOLD",
    "LEAD",
    "MENTHAOIL",
    "NATURALGAS",
    "NICKEL",
    "SILVER",
    "ZINC"
};

SharedBuffer* shared_buf = nullptr;
size_t shm_size = 0;
sem_t* mutex = nullptr;
sem_t* empty_sem = nullptr;
sem_t* full_sem = nullptr;

void cleanup_and_exit(int sig) {
    if (shared_buf && shared_buf != MAP_FAILED) {
        munmap(shared_buf, shm_size);
    }
    shm_unlink(SHM_NAME);
    if (mutex) sem_close(mutex);
    if (empty_sem) sem_close(empty_sem);
    if (full_sem) sem_close(full_sem);
    sem_unlink(SEM_MUTEX);
    sem_unlink(SEM_EMPTY);
    sem_unlink(SEM_FULL);
    printf("\nCleaned up IPC resources. Exiting.\n");
    exit(0);
}

void print_dashboard(const std::map<std::string, CommodityStats>& stats_map) {
    // Clear screen and move cursor to top-left (1,1)
    printf("\e[1;1H\e[2J");
    printf("+-------------------------------------+\n");
    printf("| Currency      |  Price   | AvgPrice |\n");
    printf("+-------------------------------------+\n");

    for (const auto& name : COMMODITIES) {
        const auto& st = stats_map.at(name);

        // Format Price with color and arrow
        const char* p_color = CYAN;
        const char* p_arrow = " ";
        if (st.price_trend > 0) {
            p_color = GREEN;
            p_arrow = "↑";
        } else if (st.price_trend < 0) {
            p_color = RED;
            p_arrow = "↓";
        }

        // Format AvgPrice with color and arrow
        const char* a_color = CYAN;
        const char* a_arrow = " ";
        if (st.avg_trend > 0) {
            a_color = GREEN;
            a_arrow = "↑";
        } else if (st.avg_trend < 0) {
            a_color = RED;
            a_arrow = "↓";
        }

        printf("| %-13s | %s%7.2lf%s%s | %s%7.2lf%s%s |\n",
               name.c_str(),
               p_color, st.current_price, p_arrow, RESET,
               a_color, st.avg_price, a_arrow, RESET);
    }

    printf("+-------------------------------------+\n");
    fflush(stdout);
}

int main(int argc, char* argv[]) {
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <BUFFER_SIZE>\n", argv[0]);
        return 1;
    }

    int buffer_size = atoi(argv[1]);
    if (buffer_size <= 0) {
        fprintf(stderr, "Error: Invalid buffer size.\n");
        return 1;
    }

    signal(SIGINT, cleanup_and_exit);

    shm_size = sizeof(SharedBuffer) + buffer_size * sizeof(BufferItem);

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

    shared_buf = (SharedBuffer*)mmap(NULL, shm_size, PROT_READ | PROT_WRITE, MAP_SHARED, shm_fd, 0);
    if (shared_buf == MAP_FAILED) {
        perror("mmap");
        return 1;
    }

    if (is_new) {
        shared_buf->in = 0;
        shared_buf->out = 0;
        shared_buf->size = buffer_size;
    }

    mutex     = sem_open(SEM_MUTEX, O_CREAT, 0666, 1);
    empty_sem = sem_open(SEM_EMPTY, O_CREAT, 0666, buffer_size);
    full_sem  = sem_open(SEM_FULL,  O_CREAT, 0666, 0);

    if (mutex == SEM_FAILED || empty_sem == SEM_FAILED || full_sem == SEM_FAILED) {
        perror("sem_open");
        return 1;
    }

    std::map<std::string, CommodityStats> stats_map;
    for (const auto& name : COMMODITIES) {
        stats_map[name] = CommodityStats{};
    }

    // Initial dashboard render with 0.00 values
    print_dashboard(stats_map);

    while (true) {
        sem_wait(full_sem);
        sem_wait(mutex);

        BufferItem item = shared_buf->items[shared_buf->out];
        shared_buf->out = (shared_buf->out + 1) % shared_buf->size;

        sem_post(mutex);
        sem_post(empty_sem);

        std::string name(item.name);
        if (stats_map.find(name) != stats_map.end()) {
            CommodityStats& st = stats_map[name];

            st.prev_price = st.current_price;
            st.current_price = item.price;

            if (st.current_price > st.prev_price) st.price_trend = 1;
            else if (st.current_price < st.prev_price) st.price_trend = -1;
            else st.price_trend = 0;

            st.history.push_back(item.price);
            if (st.history.size() > 5) {
                st.history.pop_front();
            }

            double sum = 0.0;
            for (double p : st.history) sum += p;

            st.prev_avg_price = st.avg_price;
            st.avg_price = sum / st.history.size();

            if (st.avg_price > st.prev_avg_price) st.avg_trend = 1;
            else if (st.avg_price < st.prev_avg_price) st.avg_trend = -1;
            else st.avg_trend = 0;

            print_dashboard(stats_map);
        }
    }

    return 0;
}