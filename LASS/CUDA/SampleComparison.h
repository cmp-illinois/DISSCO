// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>

namespace lass_cuda_test {

constexpr double kAbsoluteTolerance = 0.0002;
constexpr double kRelativeTolerance = 0.001;

class SampleComparison {
public:
    explicit SampleComparison(std::string_view name,
                              double absoluteTolerance = kAbsoluteTolerance,
                              double relativeTolerance = kRelativeTolerance)
        : name_(name), absoluteTolerance_(absoluteTolerance),
          relativeTolerance_(relativeTolerance) {}

    void add(double cpu, double gpu) {
        const double difference = std::fabs(cpu - gpu);
        const bool finite = std::isfinite(difference);
        const double error = finite ? difference : std::numeric_limits<double>::infinity();
        const double limit = absoluteTolerance_ + relativeTolerance_ * std::fabs(cpu);
        if (!finite || error > limit) {
            if (failures_ == 0) {
                std::cerr << std::setprecision(9) << name_ << " first mismatch at sample "
                          << samples_ << " (CPU=" << cpu << ", actual=" << gpu
                          << ", absolute error=" << error << ", limit=" << limit << ")\n";
            }
            ++failures_;
        }
        maxAbsoluteError_ = std::max(maxAbsoluteError_, error);
        squaredError_ += error * error;
        maxLimitFraction_ = std::max(maxLimitFraction_, finite ? error / limit : error);
        ++samples_;
    }

    bool report() const {
        std::cout << std::setprecision(9) << name_
                  << (failures_ == 0 ? " PASS" : " FAIL")
                  << " samples=" << samples_ << " atol=" << absoluteTolerance_
                  << " rtol=" << relativeTolerance_ << " max_abs_error=" << maxAbsoluteError_
                  << " rms_error=" << std::sqrt(squaredError_ / samples_)
                  << " max_limit_fraction=" << maxLimitFraction_
                  << " over_limit=" << failures_ << '\n';
        return failures_ == 0;
    }

private:
    std::string name_;
    double absoluteTolerance_;
    double relativeTolerance_;
    std::size_t samples_ = 0;
    std::size_t failures_ = 0;
    double maxAbsoluteError_ = 0.0;
    double squaredError_ = 0.0;
    double maxLimitFraction_ = 0.0;
};

} // namespace lass_cuda_test
