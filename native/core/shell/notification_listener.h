// Windows delivers changes only for a registered identity with notification access.
#pragma once

#include "shell/messengers.h"
#include <cstdint>
#include <memory>
#include <map>

namespace vitro {

// An update or withdrawal supersedes any in-flight lookup of the same ID.
class ToastRequests {
public:
    uint64_t Begin(uint32_t id) { return pending_[id] = ++next_; }
    void Cancel(uint32_t id) { pending_.erase(id); }
    bool Finish(uint32_t id, uint64_t token)
    {
        const auto it = pending_.find(id);
        if (it == pending_.end() || it->second != token)
            return false;
        pending_.erase(it);
        return true;
    }

private:
    uint64_t next_ = 0;
    std::map<uint32_t, uint64_t> pending_;
};

class NotificationListener {
public:
    NotificationListener(HWND notify, UINT msg, UINT accessMsg, NoticeSourceSettings sources);
    ~NotificationListener();
    NotificationListener(const NotificationListener&) = delete;
    NotificationListener& operator=(const NotificationListener&) = delete;
    void SetSources(NoticeSourceSettings sources);
    bool AccessAllowed() const;
    bool Owns(WPARAM generation) const;
    void CheckAccess();

private:
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace vitro
