// Times iln_poll in a frame loop: one host and three friends in one process, caches emptied between frames as a game would.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <stdio.h>
#include <stdlib.h>

#include "iln.h"

namespace {

constexpr int FRAMES = 700, WARM = 100, IMAGE = 500, FRIENDS = 3;

struct Game {
    decltype(&iln_host) host;
    decltype(&iln_connect) connect;
    decltype(&iln_poll) poll;
    decltype(&iln_answer) answer;
    decltype(&iln_send) send;
    decltype(&iln_close) close;
};

template <typename T>
void find(HMODULE module, const char* name, T& out)
{
    out = reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(module, name)));
}

double now()
{
    LARGE_INTEGER count, rate;
    QueryPerformanceCounter(&count);
    QueryPerformanceFrequency(&rate);
    return static_cast<double>(count.QuadPart) * 1e6 / static_cast<double>(rate.QuadPart);
}

int order(const void* a, const void* b)
{
    const double x = *static_cast<const double*>(a), y = *static_cast<const double*>(b);
    return x < y ? -1 : x > y;
}

void report(const char* name, double* times, int count)
{
    double sum = 0;
    for (int i = 0; i < count; ++i)
        sum += times[i];
    qsort(times, static_cast<size_t>(count), sizeof *times, order);
    printf("%s mean %.1f median %.1f p99 %.1f worst %.1f\n", name, sum / count, times[count / 2], times[count * 99 / 100], times[count - 1]);
}

}  // namespace

int main(int argc, char** argv)
{
    Game games[FRIENDS + 1] = {};
    if (argc != FRIENDS + 2)
        return 2;
    for (int i = 0; i <= FRIENDS; ++i) {
        HMODULE module = LoadLibraryA(argv[i + 1]);
        if (!module)
            return 3;
        find(module, "iln_host", games[i].host);
        find(module, "iln_connect", games[i].connect);
        find(module, "iln_poll", games[i].poll);
        find(module, "iln_answer", games[i].answer);
        find(module, "iln_send", games[i].send);
        find(module, "iln_close", games[i].close);
    }
    const double before = now();
    if (games[0].host(ILN_ROUTE_LOCAL, "bench", "Host", "b") != ILN_OK)
        return 4;
    printf("host_call mean %.1f\n", now() - before);
    static iln_event events[64];
    static char bytes[350000];
    static double times[FRAMES], closed[FRAMES];
    static volatile char other[8 << 20];
    for (int i = 1; i <= FRIENDS; ++i)
        games[i].connect(ILN_ROUTE_LOCAL, "bench", "Friend", "b", nullptr);
    int joined = 0;
    double frame = now();
    for (int f = 0; f < FRAMES; ++f) {
        frame += 1e6 / 60;
        while (now() < frame)
            for (size_t i = 0; i < sizeof other; i += 4096)
                other[i] = other[i] + 1;
        const bool talk = joined == FRIENDS && f % 2 == 0;
        for (int i = 1; i <= FRIENDS; ++i) {
            if (talk)
                games[i].send(ILN_PEER_HOST, 0, bytes, 100, 0);
            games[i].poll(events, 64);
        }
        if (talk)
            games[0].send(ILN_PEER_ALL, 0, bytes, 400, 0);
        if (f == IMAGE)
            games[0].send(ILN_PEER_ALL, 1, bytes, sizeof bytes, 1);
        const double start = now();
        const int count = games[0].poll(events, 64);
        times[f] = now() - start;
        for (int i = 0; i < count; ++i) {
            joined += events[i].kind == ILN_EV_PEER_IN;
            if (events[i].kind == ILN_EV_ASKS)
                games[0].answer(events[i].peer, 1, 1);
        }
    }
    for (Game& game : games)
        game.close();
    for (int f = 0; f < 100; ++f) {
        const double start = now();
        games[0].poll(events, 64);
        closed[f] = now() - start;
    }
    printf("joined %d\n", joined);
    report("playing", times + WARM, IMAGE - WARM);
    report("three_images", times + IMAGE, 60);
    report("closed", closed, 100);
    return 0;
}
