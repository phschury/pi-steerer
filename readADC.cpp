#include "readADC.hpp"
#include "Server/LTC1856.h"

#include <bitset>
#include <cmath>
#include <exception>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {
void printMeasurement(double mean, double stdDev, int places)
{
    std::cout << std::fixed << std::setprecision(places) << mean
              << '(' << std::setprecision(0) << std::round(stdDev * std::pow(10, places)) << ')';
}
}

std::array<ADCReading, 8> readAllADC(LTC1856& adc, int samplesPerChannel)
{
    if (samplesPerChannel < 2) throw std::invalid_argument("at least 2 samples are required for sample SD");
    std::array<ADCReading, 8> readings{};

    // Each transfer reads the previously selected channel and selects the next.
    adc.getADC_Code(0);
    for (std::size_t channel = 0; channel < readings.size(); ++channel) {
        auto& reading = readings[channel];
        double sumOfSquaredDeviations = 0;
        for (int sample = 0; sample < samplesPerChannel; ++sample) {
            // Select the next channel while collecting this channel's last sample.
            const auto next = static_cast<uint8_t>(
                (channel + (sample == samplesPerChannel - 1 ? 1 : 0)) % readings.size());
            reading.rawCode = adc.getADC_Code(next);
            const auto code = static_cast<int16_t>(reading.rawCode);
            const double rawVolts = adc.codeToFloat(code);
            const double delta = rawVolts - reading.rawVolts;
            reading.rawVolts += delta / (sample + 1);
            sumOfSquaredDeviations += delta * (rawVolts - reading.rawVolts);
        }

        const auto calibration = adc.getCalibration(static_cast<uint8_t>(channel));
        reading.m = calibration.m;
        reading.b = calibration.b;
        reading.rawStdDev = std::sqrt(sumOfSquaredDeviations / (samplesPerChannel - 1));
        reading.calibratedVolts = calibration.apply(reading.rawVolts);
        reading.calibratedStdDev = std::abs(calibration.m) * reading.rawStdDev;
    }
    return readings;
}

int main(int argc, char* argv[])
{
    int samplesPerChannel = defaultSamplesPerChannel;
    try {
        if (argc > 2) throw std::invalid_argument("too many arguments");
        if (argc == 2) {
            const std::string argument = argv[1];
            std::size_t parsed = 0;
            samplesPerChannel = std::stoi(argument, &parsed);
            if (parsed != argument.size() || samplesPerChannel < 2) {
                throw std::invalid_argument("invalid sample count");
            }
        }
    } catch (const std::logic_error&) {
        std::cerr << "Usage: " << argv[0] << " [samples per channel (integer >= 2, default "
                  << defaultSamplesPerChannel << ")]\n";
        return 1;
    }

    try {
        LTC1856 adc(true);
        const auto probe = adc.probeBusy();
        if (!probe.readyBefore) {
            std::cout << "BUSY probe: LOW before CONVST. Probe pulse skipped.\n";
        } else {
            std::cout << "BUSY probe: HIGH before CONVST, "
                      << (probe.sawBusyDuring ? "LOW observed during pulse" : "no LOW observed during pulse")
                      << ", " << (probe.readyAfter ? "HIGH" : "LOW") << " at end of pulse\n";
        }
        const auto readings = readAllADC(adc, samplesPerChannel);
        std::cout << samplesPerChannel << " samples per channel. Values are mean(sample SD).\n"
                  << "Channel\tRaw ADC (V)\tCalibrated (V)\tLast ADC bits\tCalibration (m * mean raw volts + b)\n";
        for (std::size_t channel = 0; channel < readings.size(); ++channel) {
            const auto& reading = readings[channel];
            std::cout << channel << '\t';
            printMeasurement(reading.rawVolts, reading.rawStdDev, 4);
            std::cout << '\t';
            printMeasurement(reading.calibratedVolts, reading.calibratedStdDev, 3);
            std::cout << "\t0b" << std::bitset<16>(reading.rawCode) << '\t'
                      << std::defaultfloat << std::setprecision(std::numeric_limits<float>::max_digits10)
                      << reading.m << " * (" << reading.rawVolts
                      << ") + (" << reading.b << ") = "
                      << std::fixed << std::setprecision(3) << reading.calibratedVolts << '\n';
        }
    } catch (const std::exception& error) {
        std::cerr << "readADC: " << error.what() << '\n';
        return 1;
    }
}
