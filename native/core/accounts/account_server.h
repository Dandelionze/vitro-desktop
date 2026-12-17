// The account book window's pipe (dev_docs/06 §4): \\.\pipe\shiyi0x7f.Vitro.Accounts.<session>, one client at a
// time, one JSON request and reply per message. Separate from the settings pipe, which the settings app
// holds while it is open. Commands run on this pipe's thread and may wait on the network.
#pragma once

#include "accounts/account_service.h"

#include <windows.h>

#include <memory>
#include <string>

namespace vitro::accounts {

std::wstring AccountsPipeName();
// One request (UTF-8 JSON) answered by `service`.
std::string HandleAccountRequest(AccountService& service, const std::string& request);

class AccountServer {
public:
    explicit AccountServer(std::shared_ptr<AccountService> service);
    ~AccountServer();
    AccountServer(const AccountServer&) = delete;
    AccountServer& operator=(const AccountServer&) = delete;

private:
    struct Shared; // what the thread uses; it outlives this object while a command is still on the network
    std::shared_ptr<Shared> shared_;
};

} // namespace vitro::accounts
