#pragma once
#include "ModelAudio.h"
#include <atomic>
#include <memory>

namespace ysm {

struct AudioTicket {
    enum Status { Waiting, Ready, Failed };
    std::atomic<Status> status{Waiting};
    std::vector<unsigned char> bytes;
};
class DeferredModelAudio {
    struct Worker;
    std::unique_ptr<Worker> worker;
public:
    DeferredModelAudio();
    ~DeferredModelAudio();
    std::shared_ptr<AudioTicket> request(std::shared_ptr<ModelAudio const> const& clip);
};
}
