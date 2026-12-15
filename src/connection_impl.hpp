#pragma once

#include "connection.hpp"
#include "params.hpp"
#include "schema.hpp"
#include <uv.h>
#include <array>

namespace nplex {

// Forward declaration
class client_impl;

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
    std::size_t length() const { return ntohl(len) + 2 * sizeof(std::uint32_t); }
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
 * Class implementing the connection interface.
 * 
 * All connection implementation details are hidden from the user.
 * All members are accessible by static libuv callbacks.
 * 
 * Main dutties are:
 * - Manage libuv resources
 * 
 * Callbacks to the client:
 * - client()->on_msg_received()
 * - client()->on_msg_delivered()
 * - client()->on_connection_established()
 * - client()->on_connection_closed()
 */
struct connection_impl final : public connection
{
    enum class state_e : std::uint8_t {
        CLOSED,
        CONNECTING,
        CONNECTED
    };

    struct connection_stats_t
    {
        std::size_t unack_msgs = 0;                 // Unacknowledged messages
        std::size_t unack_bytes = 0;                // Unacknowledged bytes
        std::size_t recv_msgs = 0;                  // Total received messages
        std::size_t recv_bytes = 0;                 // Total received bytes
        std::size_t sent_msgs = 0;                  // Total sent messages
        std::size_t sent_bytes = 0;                 // Total sent bytes
    };

    uv_tcp_t m_tcp = {};                            // Libuv tcp handle
    addr_t m_addr;                                  // Remote address (server address)
    char m_input_buffer[UINT16_MAX] = {0};          // Input buffer used by read()
    std::string m_input_msg;                        // Current incoming message
    int m_error = 0;                                // Disconnection cause
    state_e m_state = state_e::CLOSED;              // Connection state
    connection_params_t m_params;                   // Connection parameters
    connection_stats_t m_stats;                     // Connection statistics

    connection_impl(const addr_t &addr, uv_loop_t *loop, const connection_params_t &params);
    virtual ~connection_impl() override;

    virtual const addr_t & addr() const override { return m_addr; }
    virtual bool is_connected() const override { return (m_state == state_e::CONNECTED); }
    virtual bool is_closed() const override { return (m_state == state_e::CLOSED); }
    virtual int error() const override { return m_error; }

    virtual void connect() override;
    virtual void disconnect(int rc = 0) override;
    virtual void send(flatbuffers::DetachedBuffer &&buf) override;

    client_impl * client() const { return reinterpret_cast<client_impl *>(m_tcp.loop->data); }
};

} // namespace nplex
