#pragma once

#include "types.hpp"
#include "exception.hpp"
#include "transaction.hpp"
#include <stop_token>
#include <memory>
#include <future>
#include <chrono>

namespace nplex {

// Forward declaration
class client;
using client_ptr = std::shared_ptr<client>;

/**
 * Configuration parameters for the Nplex client.
 */
struct params_t
{
    std::string servers;                //!< Comma‑separated server list (ex: "host1:port1, host2:port2").
    std::string username;               //!< User name (as declared in the nplex.ini server file).
    std::string password;               //!< User password (as declared in the nplex.ini server file).
    std::size_t max_active_txs = 0;     //!< Maximum number of concurrent transactions (0 = unlimited).
    std::size_t max_unack_msgs = 0;     //!< Maximum number of output in-flight messages (0 = unlimited).
    std::size_t max_unack_bytes = 0;    //!< Maximum bytes of output in-flight messages (0 = unlimited).
    float timeout_factor = 2.5;         //!< Timeout factor (greater than 1.0, used to check for connection lost).
};

/**
 * Logger interface.
 * 
 * Extending this interface allows you to:
 *   - Handle log messages from the Nplex client.
 * 
 * By default, the Nplex client will:
 *   - Not log any message.
 * 
 * Important notes:
 *   - The log method is executed in the event loop thread.
 *   - Avoid using long-running tasks or blocking functions.
 *   - Exceptions thrown in the log method will terminate the client.
 */
class logger
{
  public:  // types

    enum class log_level_e : std::uint8_t {
        TRACE,                          //!< Trace messages.
        DEBUG,                          //!< Debug messages.
        INFO,                           //!< Informational messages.
        WARN,                           //!< Warning messages.
        ERROR                           //!< Error messages.
    };

  public:  // methods

    explicit logger(log_level_e level = log_level_e::INFO) : m_log_level{level} {}
    virtual ~logger() = default;

    /**
     * Returns the log level.
     * 
     * @return Log level.
     */
    log_level_e level() const noexcept { return m_log_level; }

    /**
     * Function used by Nplex to trace messages.
     * 
     * This function is only called if the message severity is greater than 
     * or equal to the logger's severity level.
     * 
     * This function is executed in the event loop thread. Do not block it.
     * 
     * It may be invoked simultaneously from two different threads, so the
     * implementation must be thread-safe (for example, protect output with 
     * a mutex).
     * 
     * If an exception is thrown, the client will terminate.
     * 
     * @param[in] severity Message severity.
     * @param[in] msg Message to log.
     */
    virtual void log([[maybe_unused]] log_level_e severity,
                     [[maybe_unused]] const std::string &msg) {}

  protected:  // members

    log_level_e m_log_level;
};

/**
 * Nplex connection policy interface.
 * 
 * This interface provides callback methods that determine how the
 * client reacts to connection-related events.
 *
 * Extending this interface allows you to:
 *   - Define the behavior when the server is unavailable
 *     (e.g. retry after 30 seconds).
 *   - Define the behavior when an established connection is lost.
 *
 * By default, the client will:
 *   - Terminate if the server is unavailable.
 *   - Terminate if the connection is lost.
 *
 * Important notes:
 *   - All methods are executed on the event loop thread.
 *   - Avoid long-running operations and blocking functions.
 *   - Exceptions thrown from these methods will terminate the client.
 */
class connection_policy
{
  public:

    connection_policy() = default;
    virtual ~connection_policy() = default;

    /**
     * Callback invoked when client authentication succeeds.
     * 
     * This method is called just after a successful login. At this point, 
     * the client is connected to the server, but the data‑retrieval 
     * negotiation hasn’t happened yet.
     * 
     * This function is executed in the event loop thread. Do not block it.
     * If an exception is thrown, the client will terminate.
     * 
     * @param[in] cli Nplex instance.
     * @param[in] server Server identifier (host:port).
     */
    virtual void on_connection_established([[maybe_unused]] client &cli, [[maybe_unused]] const std::string &server) {}

    /**
     * Callback invoked when the connection to the server is lost.
     * 
     * It returns the number of milliseconds to wait before attempting a reconnection. 
     * If the return value is negative terminates the client.
     * 
     * This function is executed in the event loop thread. Do not block it.
     * If an exception is thrown, the client will terminate.
     * 
     * @param[in] cli Nplex instance.
     * @param[in] server Server identifier (host:port). 
     * 
     * @return Number of milliseconds to wait before attempting a reconnection.
     *         If 0, attempts to reconnect immediately.
     *         If negative, terminates the client.
     */
    virtual std::int32_t on_connection_lost([[maybe_unused]] client &cli, [[maybe_unused]] const std::string &server) {
        return -1;
    }

    /**
     * Callback invoked when the client fails to connect to any server.
     * 
     * It returns the number of milliseconds to wait before attempting a reconnection. 
     * If the return value is negative terminates the client.
     * 
     * This function is executed in the event loop thread. Do not block it.
     * If an exception is thrown, the client will terminate.
     * 
     * @param[in] cli Nplex instance.
     * 
     * @return Number of milliseconds to wait before attempting a reconnection.
     *         If 0, attempts to reconnect immediately.
     *         If negative, terminates the client.
     */
    virtual std::int32_t on_connection_failed([[maybe_unused]] client &cli) {
        return -1;
    }

    /**
     * @brief Called when the client connection is permanently closed.
     *
     * This callback is purely informational and is invoked only once,
     * when the client stops connecting or reconnecting.
     */
    virtual void on_connection_closed([[maybe_unused]] client &cli) {}
};

/**
 * Nplex data listener interface.
 * 
 * This interface provides callback methods to handle the Nplex data events.
 * 
 * Extending this interface allows you to:
 *   - Handle initial data loading.
 *   - Handle each new update.
 * 
 * Important notes:
 *   - All these methods are executed in the event loop thread.
 *   - Avoid using long-running tasks or blocking functions.
 *   - Exceptions thrown in these methods will terminate the client.
 */
class data_listener
{
  public:

    data_listener() = default;
    virtual ~data_listener() = default;

    /**
     * Callback invoked when the initial snapshot has been fully applied.
     * 
     * When this method is called, the local database was just populated with the 
     * snapshot content. The user can now read the database content using a transaction 
     * (READ_COMMITTED suffices because no updates are granted during the function call).
     * 
     * This function is executed in the event loop thread. Do not block it.
     * If an exception is thrown, the client will terminate.
     * 
     * Use this method to update your business objects.
     * 
     * @param[in] cli Nplex instance.
     */
    virtual void on_snapshot([[maybe_unused]] client &cli) {}

    /**
     * Callback invoked when a new update has been fully applied to the local database.
     * 
     * When this method is called, changes were already applied to the local database.
     * You can use this method to update your business objects or trigger actions.
     * 
     * This function is executed in the event loop thread. Do not block it.
     * If an exception is thrown, the client will terminate.
     *
     * @param[in] cli Nplex instance.
     * @param[in] meta Transaction metadata.
     * @param[in] changes List of changes.
     */
    virtual void on_update([[maybe_unused]] client &cli, 
                           [[maybe_unused]] const meta_ptr &meta, 
                           [[maybe_unused]] const std::vector<change_t> &changes) {}
};

/**
 * Nplex session listener interface.
 * 
 * This interface provides callback methods to handle the Nplex sessions events.
 * Unlike database data, session information is not stored locally.
 * These callbacks are provided for informational purposes only.
 * 
 * Extending this interface allows you to:
 *   - Handle a sessions list.
 *   - Handle each new or closed session event.
 * 
 * Important notes:
 *   - All these methods are executed in the event loop thread.
 *   - Avoid using long-running tasks or blocking functions.
 *   - Exceptions thrown in these methods will terminate the client.
 */
class session_listener
{
  public:

    session_listener() = default;
    virtual ~session_listener() = default;

    /**
     * Callback invoked when a sessions list is received from the server.
     * 
     * This method is triggered by the fetch_sessions() method.
     * 
     * This function is executed in the event loop thread. Do not block it.
     * If an exception is thrown, it is logged and ignored.
     *
     * @param[in] cli Nplex instance.
     * @param[in] sessions List of server active sessions.
     */
    virtual void on_session_list([[maybe_unused]] client &cli, 
                                 [[maybe_unused]] const std::vector<session_t> &sessions) {}

    /**
     * Callback invoked when a session event is received from the server.
     * 
     * This method is triggered by the fetch_sessions(true) method.
     * 
     * This function is executed in the event loop thread. Do not block it.
     * If an exception is thrown, it is logged and ignored.
     * 
     * @param[in] cli Nplex instance.
     * @param[in] session Session information.
     */
    virtual void on_session_update([[maybe_unused]] client &cli, 
                                   [[maybe_unused]] const session_t &session) {}
};

/**
 * Nplex client.
 * 
 * Nplex is a centralized key-value database.
 * Each client has an in-memory copy of the database that is updated via streaming.
 * 
 * Client access data using a transaction granting the required isolation level. 
 * This transaction can be invalidated on new commits arrival.
 * 
 * To alter the database content, the client submits the transaction to the server, 
 * which commits them (and notifies to all clients) if data integrity is preserved, 
 * or rejects them if there is a conflict. 
 * 
 * PROS:
 *   - High performance (in-memory + async).
 *   - Serialization is granted (data consistency, integrity).
 * CONS:
 *   - Transaction validation delayed until submit and commit stages.
 *   - A transaction can be rejected if conflicts with an intermediate commit.
 *   - Table-locking or row-locking not available.
 *   - Significant network traffic.
 * 
 * To reduce the network traffic the client can be configured to operate only on a 
 * subset of key-values. In this case, it only receives updates for the selected keys.
 * 
 * Nplex client grants:
 *   - Strictly ordered event processing.
 *   - Thread-safe access to the database.
 *   - Data access according to the tx isolation level.
 * 
 * This class is thread-safe.
 */
class client
{
  public:  // types

    using usec = std::chrono::microseconds;

  public:  // methods

    virtual ~client() = default;

    /**
     * Client factory.
     * 
     * The server list, username and password are mandatory parameters.
     * All other parameters are optional.
     * 
     * If params.username is empty, try to get it from the NPLEX_USER environment variable.
     * If params.password is empty, try to get it from the NPLEX_PASSWORD environment variable.
     * If either parameter is still empty after this, an exception is thrown.
     * 
     * @param[in] params Connection parameters.
     * 
     * @exception nplex::nplex_exception Invalid parameters.
     */
    [[nodiscard]] static client_ptr create(const params_t &params);

    /**
     * Constant methods.
     */
    [[nodiscard]] virtual bool is_populated() const = 0;  //!< Initial data loaded; local reads are allowed (may be disconnected/out-of-sync).
    [[nodiscard]] virtual bool is_synced() const = 0;     //!< Client is connected to server and synced.
    [[nodiscard]] virtual bool is_closed() const = 0;     //!< Client was closed.

    /**
     * Register a logger to trace nplex messages.
     * 
     * By default, the Nplex client will not log any message.
     * 
     * This method must be called before run() and cannot be changed while running. 
     * If the client is already running, calling this method will throw an exception.
     * 
     * @param[in] log Logger to trace nplex messages.
     * 
     * @return Reference to the client.
     * @exception nplex_exception client-is-running.
     */
    virtual client & set_logger(const std::shared_ptr<logger> &log) = 0;

    /**
     * Register the connection policy to handle the Nplex connection events.
     * 
     * By default, the Nplex client will:
     *  - Try to connect to the first available server.
     *  - If no server is available, it will close.
     *  - After connection, if the connection is lost, it will close.
     * 
     * This method must be called before run() and cannot be changed while running. 
     * If the client is already running, calling this method will throw an exception.
     *
     * @param[in] policy Connection policy to handle Nplex connection events.
     * 
     * @return Reference to the client.
     * @exception nplex_exception client-is-running.
     */
    virtual client & set_connection_policy(const std::shared_ptr<connection_policy> &policy) = 0;

    /**
     * Register the data listener to handle the data events.
     * 
     * Allows users to manage the database in a reactive way.
     * By registering a data listener, you can handle these events and implement your 
     * custom logic reactively.
     * 
     * This method must be called before run() and cannot be changed while running. 
     * If the client is already running, calling this method will throw an exception.
     * 
     * @param[in] listener Data listener to handle data events.
     * 
     * @return Reference to the client.
     * @exception nplex_exception client-is-running.
     */
    virtual client & set_data_listener(const std::shared_ptr<data_listener> &listener) = 0;

    /**
     * Register the session listener to handle the session events.
     * 
     * Allows users to reactively handle session information received from the server.
     * Unlike database data, session information is not stored locally.
     * These callbacks are provided for informational purposes only.
     * 
     * This method must be called before run() and cannot be changed while running. 
     * If the client is already running, calling this method will throw an exception.
     * 
     * @param[in] listener Session listener to handle session events.
     * 
     * @return Reference to the client.
     * @exception nplex_exception client-is-running.
     */
    virtual client & set_session_listener(const std::shared_ptr<session_listener> &listener) = 0;

    /**
     * Set the initial revision to load.
     * 
     * By default, the client loads the latest revision available on the server.
     * 
     * This method must be called before run() and cannot be changed while running. 
     * If the client is already running, calling this method will throw an exception.
     * 
     * @param[in] rev Initial revision.
     * 
     * @return Reference to the client.
     * @exception nplex_exception client-is-running.
     */
    virtual client & set_initial_rev(rev_t rev) = 0;

    /**
     * Run the client event loop.
     * 
     * This method blocks until:
     *  - the stop_token is triggered, or
     *  - close() method is called, or
     *  - client is unable to connect or reconnect to any server, or
     *  - an error occurs.
     * 
     * IMPORTANT: Ensure that the client shared_ptr remains alive 
     * for the entire duration of run(). If you call run() from 
     * another thread, keep a shared_ptr copy in that thread.
     * 
     * Example:
     *   auto cli = nplex::client::create(params);
     *   std::thread t([cli]() mutable { cli->run(stop_token); });
     *   // The lambda captures a copy of the shared_ptr
     * 
     * @param[in] st Stop token to interrupt the event loop.
     */
    virtual void run(std::stop_token st) noexcept = 0;

    /**
     * Blocks until the client reaches the target state.
     * 
     * @param[in] timeout Maximum time to wait for the target state. 
     *                    If the timeout is reached, returns false.
     * 
     * @return true if the target state is reached, 
     *         false if the timeout is reached.
     * 
     * @exception nplex_exception If closed, or closed while waiting for.
     */
    virtual bool wait_for_populated(millis_t timeout = millis_t::max()) = 0;
    virtual bool wait_for_synced(millis_t timeout = millis_t::max()) = 0;
    virtual bool wait_for_closed(millis_t timeout = millis_t::max()) = 0;

    /**
     * Create a new transaction.
     * 
     * It will be automatically updated on each commit.
     * The transaction can be invalidated if it conflicts with commit. 
     * In this case, the transaction is marked as dirty (invalidated) and 
     * the user must discard it and create a new one, or force the commit
     * with the dirty flag if allowed (not recommended, use with care).
     * 
     * Use transaction methods to read/alter the local data. Use the tx::submit() 
     * method to try to commit the transaction, or tx::discard() to abort it.
     * 
     * @param[in] isolation Isolation level.
     * @param[in] read_only Read-only flag.
     * 
     * @return The transaction.
     * 
     * @exception nplex_exception not-connected, max-tx-exceeded.
     */
    [[nodiscard]] virtual tx_ptr create_tx(transaction::isolation_e isolation = transaction::isolation_e::READ_COMMITTED, bool read_only = false) = 0;

    /**
     * Fetch the list of active sessions from the server.
     * 
     * @param[in] enable_stream If true, the client will also receive the stream 
     *                  of session events after the initial list. This stream can 
     *                  be read using the on_session_update() listener method. 
     * 
     * @return The list of active sessions at the time of the request, 
     *         or an exception if there is a problem.
     * 
     * @exception nplex_exception Not-connected, too-many-requests, no-permissions.
     */
    virtual std::future<std::vector<session_t>> fetch_sessions(bool enable_stream = false) = 0;

    /**
     * Sends a ping command to the server.
     * 
     * @param[in] payload Payload to send with the ping command.
     * 
     * @return Future with the microseconds elapsed between the method call and
     *         the reception of the ping response, or the exception if the client 
     *         is closed while waiting for the response.
     * 
     * @exception nplex_exception Not-connected, too-many-requests.
     */
    virtual std::future<usec> ping(const std::string &payload = "") = 0;

    /**
     * Request asynchronous shutdown of the client.
     * 
     * The event loop is stopped and the run() task finishes.
     * Pending outgoing commands and unresolved responses are dropped.
     * 
     * @note This method is async and thread-safe, it can be called from a callback.
     * 
     * @exception nplex_exception Too-many-requests.
     */
    virtual void close() = 0;

  protected:  // methods

    client() = default;

    // Prevent copying and moving
    client(const client&) = delete;
    client& operator=(const client&) = delete;
    client(client&&) = delete;
    client& operator=(client&&) = delete;
};

} // namespace nplex
