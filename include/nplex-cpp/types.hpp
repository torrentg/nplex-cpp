#pragma once

#include "cstring.hpp"
#include "counted_ptr.hpp"
#include <string>
#include <chrono>
#include <memory>
#include <cstddef>
#include <cstdint>
#include <charconv>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <system_error>

namespace nplex {

//! Database revision (incremental number).
using rev_t = std::uint64_t;

//! Database key type (string).
using key_t = gto::cstring;

//! Database value type (binary content).
using value_t = gto::cstring;

//! Database timestamps (milliseconds from epoch time).
using millis_t = std::chrono::milliseconds;

//! User name (string).
using username_t = gto::cstring;

//! Transaction metadata.
struct meta_t
{
    rev_t rev;                      //!< Revision at transaction creation.
    username_t username;            //!< Transaction creator.
    millis_t timestamp;             //!< Creation timestamp (milliseconds since Unix epoch, UTC).
    std::uint32_t tx_type;          //!< Transaction type (user-defined).
};

using meta_ptr = gto::counted_ptr<const meta_t>;

/**
 * Database value.
 * 
 * Includes the value data and its metadata.
 * 
 * The syntactic-sugar methods are not used internally; they are provided
 * for convenience. Feel free to adapt or extend them as needed.
 * 
 * This class is immutable.
 */
class stored_value_t
{
  public:  // Methods

    // Constructor.
    stored_value_t(const value_t &value, meta_ptr meta) : m_value{value}, m_meta{std::move(meta)} {}
    stored_value_t(value_t &&value, meta_ptr meta) : m_value{std::move(value)}, m_meta{std::move(meta)} {}

    // Getters
    const meta_ptr & meta() const { return m_meta; }
    const value_t & value() const { return m_value; }

    // Accessors
    rev_t rev() const { return (m_meta ? m_meta->rev : 0); }
    const username_t & username() const { return (m_meta ? m_meta->username : empty_username); }
    millis_t timestamp() const { return (m_meta ? m_meta->timestamp : millis_t{0}); }
    std::uint32_t tx_type() const { return (m_meta ? m_meta->tx_type : 0); }
    const char * data() const { return m_value.data(); }
    std::size_t size() const { return m_value.size(); }

    // Some syntactic sugar
    std::string_view as_string() const { return m_value.view(); }
    bool as_bool() const { return (m_value == "true" || m_value == "1"); }
    millis_t as_millis() const { return millis_t{as_number<std::int64_t>()}; }
    template<typename T> 
    T as_number() const {
        T value{};
        const char* begin = m_value.data();
        const char* end = begin + m_value.size();
        auto result = std::from_chars(begin, end, value);
        if (result.ec != std::errc() || result.ptr != end)
            throw std::invalid_argument("Invalid numeric conversion");
        return value;
    }
    template<typename T>
    T as_number_or(const T &default_value) const {
        try {
            return as_number<T>();
        }
        catch (const std::exception &) {
            return default_value;
        }
    }

  private:  // Members
    static const username_t empty_username;
    value_t m_value;
    meta_ptr m_meta;
};

//! Pointer to database value.
using stored_value_ptr = gto::counted_ptr<const stored_value_t>;

/**
 * Struct used to report changes in the database content after an update.
 */
struct change_t
{
    enum class action_e : std::uint8_t {
        CREATE,
        UPDATE,
        DELETE
    };

    action_e action;
    key_t key;
    stored_value_ptr new_value;    // DELETE = nullptr
    stored_value_ptr old_value;    // CREATE = nullptr
};

/**
 * Struct used to report session information when a client connects 
 * or disconnects from the server.
 */
struct session_t
{
    enum class status_e : std::uint8_t {
        CONNECTED,
        CATCHING_UP,
        LIVE,
        DISCONNECTED
    };

    std::string username;   //!< User name
    std::string address;    //!< Peer address (host:port)
    millis_t since;         //!< Connection start (UTC millis since epoch)
    status_e status;        //!< Session status
};

} // namespace nplex
