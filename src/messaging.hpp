#pragma once

#include "nplex-cpp/types.hpp"
#include "schema.hpp"
#include <uv.h>
#include <array>
#include <string>

namespace nplex {

// Forward declarations
class transaction_impl;
using tx_impl_ptr = std::shared_ptr<transaction_impl>;

/**
 * Network frame:
 * 
 *  +--------------+--------------+-------------------+
 *  | length       | checksum     | content           |
 *  +--------------+--------------+-------------------+
 *  | 4 bytes      | 4 bytes      | N bytes           |
 *  | big-endian   | big-endian   | flatbuffer        |
 *  +--------------+--------------+-------------------+
 * 
 * - length: Content length in bytes
 * - checksum: CRC32 of content
 * - content: FlatBuffer Message
 */

/**
 * This class is designed to minimize the number of memory allocations 
 * and copies when sending messages to the network.
 *   - uv_write_t object
 *   - array of uv_buf_t (required to pass multiple buffers to uv_write)
 *   - length and checksum
 *   - message content
 */
struct outgoing_network_frame_t
{
    uv_write_t req;
    std::array<uv_buf_t, 2> buf;
    std::uint32_t len;          // Content length in bytes (big-endian)
    std::uint32_t checksum;     // CRC32 of content (big-endian)
    flatbuffers::DetachedBuffer content;

    outgoing_network_frame_t(flatbuffers::DetachedBuffer &&msg);
    std::uint32_t length() const { return ntohl(len) + 2 * sizeof(std::uint32_t); }

    static inline std::size_t length(const flatbuffers::DetachedBuffer &buf) noexcept {
        return 2 * sizeof(std::uint32_t) + buf.size();
    }
};

/**
 * Parse a network frame.
 * 
 * Checks the frame integrity and returns the flatbuffer message.
 * 
 * @param[in] ptr Pointer to received data.
 * @param[in] len Length of received data.
 * 
 * @return The message or 
 *         nullptr on error.
 */
const msgs::Message * parse_network_frame(const char *ptr, std::size_t len);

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
