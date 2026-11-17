#pragma once
#include <JuceHeader.h>
#include <complex>
#include "mapa_fx.h"

/** Réponse en fréquence de la chaîne (filtres 12 dB/oct Butterworth + trois biquads de l'EQ),
 *  mêmes coefficients que le firmware. Sert à la courbe du panneau ; testée dans la probe. */
namespace FxResponse
{
constexpr double kSampleRate = 48000.0;

inline double eqDb (const mapa_fx_config_t& c, double hz)
{
    if (! c.enabled || ! c.eq_on || ! (c.modules & MAPA_FX_EQ)) return 0;
    double gain = 1;
    const double w = juce::MathConstants<double>::twoPi * hz / kSampleRate;
    const std::complex<double> z = std::polar (1.0, -w);
    for (const auto& b : c.eq)
    {
        const double a = std::pow (10.0, b.db / 40.0), omega = juce::MathConstants<double>::twoPi * std::min ((double) b.hz, 21600.0) / kSampleRate;
        const double alpha = std::sin (omega) / (2 * b.q), co = std::cos (omega);
        gain *= std::abs (((1 + alpha * a) - 2 * co * z + (1 - alpha * a) * z * z) / ((1 + alpha / a) - 2 * co * z + (1 - alpha / a) * z * z));
    }
    return 20 * std::log10 (std::max (gain, 1e-8));
}

/** Coupe-bas et coupe-haut du second ordre (Q = 0,707) : |H|² = r⁴ / (1 + r⁴) et 1 / (1 + r⁴), r = f / fc. */
inline double filtersDb (const mapa_fx_config_t& c, double hz)
{
    if (! c.enabled || ! c.filters_on || ! (c.modules & MAPA_FX_FILTERS)) return 0;
    double db = 0;
    if (c.hpf_hz >= 20) { const double r4 = std::pow (hz / c.hpf_hz, 4.0); db += 10 * std::log10 (std::max (r4 / (1 + r4), 1e-12)); }
    if (c.lpf_hz >= 20) { const double r4 = std::pow (hz / c.lpf_hz, 4.0); db += 10 * std::log10 (std::max (1 / (1 + r4), 1e-12)); }
    return db;
}

inline double totalDb (const mapa_fx_config_t& c, double hz) { return eqDb (c, hz) + filtersDb (c, hz); }

/** Échelle logarithmique 20 Hz → 20 kHz sur [0, 1]. */
inline double hzToNorm (double hz) { return std::log (juce::jlimit (20.0, 20000.0, hz) / 20.0) / std::log (1000.0); }
inline double normToHz (double n) { return 20.0 * std::pow (1000.0, juce::jlimit (0.0, 1.0, n)); }
} // namespace FxResponse
