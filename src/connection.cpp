#include "connection.hpp"
#include "connection_impl.hpp"

// ==========================================================
// connection methods
// ==========================================================

std::unique_ptr<nplex::connection> nplex::connection::create(const addr_t &addr, uv_loop_t *loop, const connection_params_t &params)
{
    return std::make_unique<connection_impl>(addr, loop, params);
}
