#include "nplex-cpp/client.hpp"
#include "client_impl.hpp"

// ==========================================================
// Internal (static) functions
// ==========================================================

static nplex::client_params_t convert_params(const nplex::params_t &params)
{
    nplex::client_params_t ret;

    if (params.username.empty())
    {
        auto *nplex_user = std::getenv("NPLEX_USER");

        if (!nplex_user || !*nplex_user)
            throw nplex::nplex_exception("user not found");

        ret.username = std::string{nplex_user};
    }
    else 
        ret.username = params.username;

    if (params.password.empty())
    {
        auto *nplex_pswd = std::getenv("NPLEX_PASSWORD");

        if (!nplex_pswd || !*nplex_pswd)
            throw nplex::nplex_exception("password not found");

        ret.password = std::string{nplex_pswd};
    }
    else 
        ret.password = params.password;

    ret.max_active_txs = (params.max_active_txs == 0 ? UINT32_MAX : params.max_active_txs);

    if (params.servers.empty())
        throw nplex::nplex_exception("servers not found");

    std::string addr;
    std::istringstream ss(params.servers);

    while (std::getline(ss, addr, ',')) {
        addr.erase(0, addr.find_first_not_of(' ')); // trim leading spaces
        addr.erase(addr.find_last_not_of(' ') + 1); // trim trailing spaces
        ret.servers.push_back(nplex::addr_t{addr}); // validate address format
    }

    if (ret.servers.empty())
        throw nplex::nplex_exception("no valid servers found");

    if (params.timeout_factor <= 1.0)
        throw nplex::nplex_exception("timeout factor <= 1.0");

    ret.connection.timeout_factor = params.timeout_factor;

    ret.connection.max_unack_msgs = (params.max_unack_msgs == 0 ? UINT32_MAX : params.max_unack_msgs);
    ret.connection.max_unack_bytes = (params.max_unack_bytes == 0 ? UINT32_MAX : params.max_unack_bytes);

    return ret;
}

// ==========================================================
// client definitions
// ==========================================================

nplex::client_ptr nplex::client::create(const params_t &params)
{
    auto cli_params = convert_params(params);

    return std::make_shared<client_impl>(cli_params);
}
