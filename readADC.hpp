#pragma once

#include <array>
#include <cstdint>

class LTC1856;

struct ADCReading {
    std::uint16_t rawCode;
    double rawVolts;
    double calibratedVolts;
    double rawStdDev;
    double calibratedStdDev;
    float m;
    float b;
};

constexpr int defaultSamplesPerChannel = 100;
std::array<ADCReading, 8> readAllADC(LTC1856& adc, int samplesPerChannel = defaultSamplesPerChannel);
