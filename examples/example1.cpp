#include "nplex-cpp/client.hpp"
#include "policies.hpp"
#include "loggers.hpp"
#include <unistd.h>
#include <iostream>
#include <thread>

static std::string to_iso8601(std::chrono::milliseconds ms_since_epoch)
{
    using namespace std::chrono;

    auto secs = duration_cast<seconds>(ms_since_epoch); 
    auto millis = duration_cast<milliseconds>(ms_since_epoch - secs).count(); 

    std::ostringstream oss; 
    std::time_t t = secs.count(); 
    std::tm tm_utc; 

    gmtime_r(&t, &tm_utc);

    oss << std::put_time(&tm_utc, "%Y-%m-%dT%H:%M:%S"); 
    oss << '.' << std::setw(3) << std::setfill('0') << millis << 'Z'; 

    return oss.str();
}

static void print_database_content(const nplex::client_ptr &cli)
{
    auto tx = cli->create_tx();

    std::cout << std::endl;
    std::cout << "Nplex database content at rev " << tx->rev() << std::endl;
    std::cout << "-------------------------------------------" << std::endl;

    tx->for_each([counter = 0](const nplex::key_t &key, const nplex::stored_value_t &value) mutable {
        std::cout << ++counter << ". ";
        std::cout << key << " = " << value.as_string() << std::endl;
        std::cout << "  rev: " << value.rev() << std::endl;
        std::cout << "  timestamp: " << to_iso8601(value.timestamp()) << std::endl;
        std::cout << "  user: " << value.username() << std::endl;
        std::cout << "  tx_type: " << value.tx_type() << std::endl;
        return true;
    });

    //tx->discard();
}

static void measure_latency(const nplex::client_ptr &cli)
{
    auto ping = cli->ping("Hello Nplex!");
    std::cout << "Ping response received in " << ping.get().count() << " microseconds" << std::endl;
}

static const char *to_str(nplex::session_t::status_e status)
{
    switch (status)
    {
        case nplex::session_t::status_e::CONNECTED:     return "CONNECTED";
        case nplex::session_t::status_e::CATCHING_UP:   return "CATCHING_UP";
        case nplex::session_t::status_e::LIVE:          return "LIVE";
        case nplex::session_t::status_e::DISCONNECTED:  return "DISCONNECTED";
        default:                                        return "UNKNOWN";
    }
}

static void print_active_sessions(const nplex::client_ptr &cli)
{
    auto future = cli->fetch_sessions(false);
    auto sessions = future.get();

    std::cout << std::endl;
    std::cout << "List of active sessions" << std::endl;
    std::cout << "-----------------------" << std::endl;

    std::size_t index = 0;

    for (const auto &session : sessions)
    {
        std::cout << ++index << ". ";
        std::cout << "username: " << session.username << std::endl;
        std::cout << "  address: " << session.address << std::endl;
        std::cout << "  status: " << to_str(session.status) << std::endl;
        std::cout << "  since: " << to_iso8601(session.since) << std::endl;
    }
}

static void update_content(const nplex::client_ptr &cli)
{
    auto tx = cli->create_tx(nplex::transaction::isolation_e::SERIALIZABLE, false);

    int num = tx->read_or("rct.gates.3.open", "0")->as_number_or<int>(42);

    num++;
    tx->upsert("rct.gates.3.open", std::to_string(num));                          // text content
    tx->upsert("rct.gates.3.num", {reinterpret_cast<char*>(&num), sizeof(num)});  // binary content
    tx->type(42);

    try {
        auto submit_result = tx->submit().get();

        if (submit_result == nplex::transaction::submit_e::COMMITTED)
            std::cout << "Transaction committed successfully" << std::endl;
        else
            std::cout << "Transaction rejected: " << static_cast<int>(submit_result) << std::endl;

    } catch (const std::exception &e) {
        std::cerr << "Transaction failed: " << e.what() << std::endl;
    }
}

int main()
{
    try {
        // Configure connection parameters
        nplex::params_t params = {
            .servers  = "localhost:14022, localhost:8081",
            .username = "admin",
            .password = "s3cr3t"
        };

        // Create client instance
        auto cli = nplex::client::create(params);

        // Attach logger
        auto logger = std::make_shared<nplex::simple_logger>(nplex::logger::log_level_e::INFO);
        cli->set_logger(logger);

        // Attach policy
        auto connection_policy = std::make_shared<nplex::reconnect_policy>(3, 2000, true);
        cli->set_connection_policy(connection_policy);

        // Set the initial revision for the client (if not set loads from last revision)
        cli->set_initial_rev(140000);

        // Start the nplex event loop in a dedicated thread
        std::jthread worker([cli](std::stop_token st) {
            cli->run(std::move(st));
        });

        cli->wait_for_synced();
        print_active_sessions(cli);
        print_database_content(cli);
        measure_latency(cli);
        update_content(cli);

        // Wait until a signal is received
        //while (true) pause();

        // Close the database, alternatively you can call `cli->close();`
        //worker.request_stop();

        return EXIT_SUCCESS;
    }
    catch (const std::exception &e) {
        std::cerr << "Error: " << e.what() << '\n';
        return EXIT_FAILURE;
    }
}
