#pragma once

#include "cstring.hpp"
#include "counted_ptr.hpp"
#include <string>
#include <chrono>
#include <memory>
#include <cstddef>
#include <cstdint>
#include <cstring>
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
 * Database value and its metadata.
 * 
 * Provides read-only access to the stored value and its metadata.
 *
 * The syntactic-sugar methods are provided for convenience and are not
 * used internally. Feel free to adapt or extend them as needed.
 *
 * This class is immutable.
 */
class stored_value_t
{
  public:  // Methods

    // Constructors
    stored_value_t(const value_t &value, meta_ptr meta) 
        : m_value{value}, m_meta{std::move(meta)} {}

    stored_value_t(value_t &&value, meta_ptr meta) 
        : m_value{std::move(value)}, m_meta{std::move(meta)} {}

    // Metadata accessors
    rev_t rev() const noexcept { 
        return (m_meta ? m_meta->rev : 0);
    }

    const username_t & username() const noexcept {
        return (m_meta ? m_meta->username : empty_username);
    }

    millis_t timestamp() const noexcept { 
        return (m_meta ? m_meta->timestamp : millis_t{0});
    }

    std::uint32_t tx_type() const noexcept {
        return (m_meta ? m_meta->tx_type : 0);
    }

    // Value accessors
    std::string_view view() const noexcept {
        return m_value.view();
    }

    const char * data() const noexcept {
        return m_value.data();
    }
    std::size_t size() const noexcept {
        return m_value.size();
    }

    // Some syntactic sugar
    std::string_view as_string() const noexcept {
        return m_value.view();
    }

    // Returns the value as a boolean, assuming it contains an string
    bool as_bool() const {
        if (m_value == "true" || m_value == "1")
            return true;
        if (m_value == "false" || m_value == "0")
            return false;
        throw std::invalid_argument("invalid boolean conversion");
    }

    bool as_bool_or(bool default_value) const {
        try {
            return as_bool();
        }
        catch (const std::invalid_argument &) {
            return default_value;
        }
    }

    // Returns the value as a number, assuming it contains an string
    template<typename T> 
    T as_number() const
    {
        static_assert((std::is_integral_v<T> && !std::is_same_v<T, bool>) || std::is_floating_point_v<T>);

        T value{};
        auto sv = view();

        auto result = std::from_chars(sv.data(), sv.data() + sv.size(), value);

        if (result.ec != std::errc{} || result.ptr != sv.data() + sv.size())
            throw std::invalid_argument("invalid numeric conversion");

        return value;
    }

    template<typename T>
    T as_number_or(const T &default_value) const {
        try {
            return as_number<T>();
        }
        catch (const std::invalid_argument &) {
            return default_value;
        }
    }

    // Returns the binary value as type T
    template<typename T>
    T as() const {
        static_assert(std::is_trivially_copyable_v<T>);

        if (size() != sizeof(T))
            throw std::invalid_argument("invalid value size");

        T result;
        std::memcpy(&result, data(), sizeof(T));
        return result;
    }

    template<typename T>
    T as_or(const T &default_value) const {
        try {
            return as<T>();
        }
        catch (const std::invalid_argument &) {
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
 * Struct used to report database changes after an update.
 */
struct change_t
{
    enum class action_e : std::uint8_t {
        CREATE,
        UPDATE,
        DELETE
    };

    action_e action;                //!< Type of change
    key_t key;                      //!< Key affected by the change
    stored_value_ptr new_value;     //!< New value after the change (DELETE = nullptr)
    stored_value_ptr old_value;     //!< Old value before the change (CREATE = nullptr)
};

/**
 * Struct used to report database sessions information.
 */
struct session_t
{
    enum class status_e : std::uint8_t {
        CONNECTED,
        CATCHING_UP,
        LIVE,
        DISCONNECTED
    };

    std::string username;           //!< User name
    std::string address;            //!< Server address (host:port)
    millis_t since;                 //!< Connection start (UTC millis since epoch)
    status_e status;                //!< Session status
};

} // namespace nplex
