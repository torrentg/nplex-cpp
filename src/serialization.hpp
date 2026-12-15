#pragma once

#include "nplex-cpp/types.hpp"
#include <flatbuffers/flatbuffers.h>

namespace nplex {

// Forward declarations
class transaction_impl;
using tx_impl_ptr = std::shared_ptr<transaction_impl>;

/**
 * Helper functions to create messages.
 */
flatbuffers::DetachedBuffer create_ping_request(std::size_t cid, const std::string &payload);
flatbuffers::DetachedBuffer create_login_request(std::size_t cid, const std::string &user, const std::string &password);
flatbuffers::DetachedBuffer create_snapshot_request(std::size_t cid, rev_t rev);
flatbuffers::DetachedBuffer create_updates_request(std::size_t cid, rev_t rev);
flatbuffers::DetachedBuffer create_submit_request(std::size_t cid, rev_t urev, bool force, const tx_impl_ptr &tx);
flatbuffers::DetachedBuffer create_sessions_request(std::size_t cid, bool stream);
flatbuffers::DetachedBuffer create_updates_ack(rev_t urev);

} // namespace nplex
