#pragma once

#include <cstdint>

namespace spirula::cluster {

// ChildFile names the inherited read end; the parent writes one stop byte.
inline constexpr char kTrainControlEnv[] = "SS_TRAIN_CONTROL";
inline constexpr char kTrainStopByte = 'S';

// Owned by the headless trainer. Poll at step boundaries, without a reader
// thread; EOF alone is not a stop request.
class TrainControl {
public:
    TrainControl();
    ~TrainControl();
    TrainControl(const TrainControl&) = delete;
    TrainControl& operator=(const TrainControl&) = delete;

    explicit operator bool() const { return read_end_ != 0; }
    bool take_stop();

private:
    void close_pipe();
    std::uintptr_t read_end_ = 0;
};

}  // namespace spirula::cluster
