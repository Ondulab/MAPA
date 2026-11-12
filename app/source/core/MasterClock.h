#pragma once

#include <chrono>
#include <cstdint>

/**
 * Horloge maître MAPA : microsecondes monotones depuis le lancement de l'app.
 * Tous les temps du protocole (t_start de /mapa/play, t2/t3 de la synchro)
 * sont exprimés dans cette base. Les nœuds estiment leur offset par rapport à
 * elle (synchro de type NTP, cf. protocol/PROTOCOL.md §Synchro).
 */
namespace MasterClock
{
inline int64_t nowUs() noexcept
{
    using namespace std::chrono;
    static const auto t0 = steady_clock::now();
    return duration_cast<microseconds>(steady_clock::now() - t0).count();
}
} // namespace MasterClock
