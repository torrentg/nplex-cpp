#pragma once

#include "nplex-cpp/client.hpp"
#include <stdexcept>
#include <chrono>

/**
 * @file
 * @brief Basic implementations of common connection policies.
 *
 * The classes in this file serve as examples of how to implement
 * connection policies in nplex. They cover the most common connection
 * scenarios. 
 */

namespace nplex {

/**
 * Connection policy that fails on any connection error.
 *
 * This policy will terminate the client if any connection is lost
 * or if it fails to connect to any server.
 * 
 * This is the default connection policy in nplex.
 */
class fail_policy : public nplex::connection_policy
{
  public:
    fail_policy() = default;
    virtual ~fail_policy() override = default;
};

/**
 * @brief Connection policy with automatic reconnection.
 *
 * Attempts to reconnect at a fixed interval when the connection is lost
 * or when no server can be reached, up to a configurable number of attempts.
 *
 * If retry_initial_connection is disabled, the client stops immediately if the
 * initial connection attempt fails. Once a connection has been established,
 * normal reconnection behavior applies.
 * 
 * Example usage:
 * @code
 * auto policy = std::make_shared<reconnect_policy>();
 * *policy.max_attempts(5)
 *        .reconnect_interval_ms(2000)
 *        .retry_initial_connection(true)
 *        .min_connection_duration_ms(5000);
 * nplex_client->set_connection_policy(policy);
 * @endcode
 */
class reconnect_policy : public nplex::connection_policy
{
  public:

    reconnect_policy() = default;
    reconnect_policy(std::uint32_t max_attempts, std::uint32_t reconnect_interval_ms, bool retry_initial_connection = false, std::uint32_t min_connection_duration_ms = 10000) :
        m_retry_initial_connection(retry_initial_connection), 
        m_reconnect_interval_ms(static_cast<std::int32_t>(reconnect_interval_ms)), 
        m_max_reconnection_attempts(max_attempts), 
        m_min_connection_duration(std::chrono::milliseconds(min_connection_duration_ms)) {}
    virtual ~reconnect_policy() override = default;

    //!< Set the maximum number of connection attempts in one cycle (including the first attempt).
    reconnect_policy & max_attempts(std::uint32_t value) {
        m_max_reconnection_attempts = value;
        return *this;
    }

    //!< Set the interval between reconnection attempts, in milliseconds.
    reconnect_policy & reconnect_interval_ms(std::uint32_t value) {
        m_reconnect_interval_ms = static_cast<std::int32_t>(value);
        return *this;
    }

    //!< Set whether to retry if the initial connection attempt fails.
    reconnect_policy & retry_initial_connection(bool value) {
        m_retry_initial_connection = value;
        return *this;
    }

    //!< Set the minimum duration for which a connection must remain established to reset the reconnection attempts counter.
    reconnect_policy & min_connection_duration_ms(std::uint32_t value) {
        m_min_connection_duration = std::chrono::milliseconds(value);
        return *this;
    }

    virtual void on_connection_established([[maybe_unused]] nplex::client &cli, [[maybe_unused]] const std::string &server) override
    {
        m_num_successful_connections++;
        m_connection_time = clock::now();
    }

    virtual std::int32_t on_connection_lost([[maybe_unused]] nplex::client &cli, [[maybe_unused]] const std::string &server) override
    {
        // Reset reconnection attempts if the connection lasted long enough
        if (clock::now() - m_connection_time >= m_min_connection_duration)
            m_num_reconnection_attempts = 0;

        // Close the connection if the maximum number of reconnection attempts has been reached
        if (m_num_reconnection_attempts >= m_max_reconnection_attempts)
            return -1;

        // Otherwise, attempt to reconnect immediately.
        return 0;
    }

    virtual std::int32_t on_connection_failed([[maybe_unused]] nplex::client &cli) override
    {
        // If this is the first connection attempt and startup retries are disabled, close the client
        if (m_num_successful_connections == 0 && !m_retry_initial_connection)
            return -1;

        // Count the just-failed attempt.
        ++m_num_reconnection_attempts;

        // Maximum number of attempts reached, close the client
        if (m_num_reconnection_attempts >= m_max_reconnection_attempts)
            return -1;

        // Attempt to reconnect after the specified interval
        return m_reconnect_interval_ms;
    }

  private:

    using clock = std::chrono::steady_clock;

    // Configurable parameters
    bool m_retry_initial_connection = false;
    std::int32_t m_reconnect_interval_ms = 1000;
    std::uint32_t m_max_reconnection_attempts = 30;
    std::chrono::milliseconds m_min_connection_duration{10000};

    // Runtime state
    std::uint32_t m_num_reconnection_attempts = 0;
    std::uint32_t m_num_successful_connections = 0;
    clock::time_point m_connection_time;
};

} // namespace nplex
