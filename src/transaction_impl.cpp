#include "nplex-cpp/exception.hpp"
#include "transaction_impl.hpp"
#include "client_impl.hpp"
#include "utils.hpp"
#include "match.h"
#include <cstring>
#include <cassert>

std::atomic<std::uint64_t> nplex::transaction_impl::seq_id{1};

// ==========================================================
// transaction_impl methods
// ==========================================================

nplex::transaction_impl::transaction_impl(client_impl_ptr client, isolation_e isolation, bool read_only) : 
    m_id{seq_id++}, m_client{std::move(client)}, m_isolation_level{isolation}, 
    m_state{state_e::OPEN}, m_read_only{read_only}
{
    if (auto cli = m_client.lock()) {
        set_logger(cli->logger());
        m_store = cli->store();
        m_user = cli->user();
    } else {
        throw std::logic_error("Client is not available");
    }

    if (!m_store)
        throw std::logic_error("Store is not available");

    if (!m_user)
        throw std::logic_error("User is not available");

    m_rev_creation = m_store->rev();

    log_debug("Tx {} created, isolation={}, read_only={}", m_id, to_str(isolation), read_only);
}

nplex::transaction_impl::transaction_impl(store_ptr store, isolation_e isolation, bool read_only) : 
    m_id{seq_id++}, m_store{store}, m_isolation_level{isolation}, 
    m_state{state_e::OPEN}, m_read_only{read_only}
{
    m_rev_creation = m_store->rev();

    log_debug("Tx {} created, isolation={}, read_only={}", m_id, to_str(isolation), read_only);
}

nplex::transaction_impl::~transaction_impl()
{
    discard();
    log_debug("Tx {} destroyed", m_id);
}

void nplex::transaction_impl::discard()
{
    set_state(state_e::DISCARDED);

    try {
        std::lock_guard<decltype(m_mutex_promise)> lock_promise(m_mutex_promise);

        m_promise.set_exception(
            std::make_exception_ptr(nplex_exception("Transaction was discarded"))
        );
    }
    catch (...) {
        // do nothing
    }
}

void nplex::transaction_impl::set_state(state_e state)
{
    if (is_closed() || state == m_state)
        return;

    log_debug("Tx {} changed from {} to {}", m_id, to_str(m_state), to_str(state));

    m_state = state;
}

nplex::rev_t nplex::transaction_impl::rev() const
{
    switch(m_isolation_level)
    {
        case isolation_e::REPEATABLE_READ:
        case isolation_e::READ_COMMITTED: {
            return m_store->rev();
        }
        case isolation_e::SERIALIZABLE:
            return m_rev_creation;
        default:
            throw std::logic_error("Invalid isolation level");
    }
}

nplex::stored_value_ptr nplex::transaction_impl::read(const char *key, bool add_dependency)
{
    if (!is_valid_key(key))
        throw nplex_exception("Trying to read an invalid key: {}", key);

    if (m_state != state_e::OPEN)
        throw nplex_exception("Transaction is not open");

    std::lock_guard<decltype(m_mutex_items)> lock_items(m_mutex_items);

    // Search for the key in the transaction
    auto it_tx = m_items.find(key);

    // Case: key was previously read, upserted or deleted in this transaction
    if (it_tx != m_items.end())
    {
        if (std::get<action_e>(it_tx->second) == action_e::DELETE)
            return {};

        if (std::get<stored_value_ptr>(it_tx->second) == nullptr)
            return {};

        if (std::get<action_e>(it_tx->second) == action_e::SNAPSHOT) {
            std::get<action_e>(it_tx->second) = action_e::READ;
            m_dirty = true;
        }

        if (add_dependency)
            this->depends_on(key);

        return std::get<stored_value_ptr>(it_tx->second);
    }

    std::lock_guard<decltype(m_store->m_mutex)> lock_store(m_store->m_mutex);

    // Search for the key in the database
    auto it_store = m_store->m_data.find(key);

    // Case: key does not exist in the database
    if (it_store == m_store->m_data.end()) {
        if (m_isolation_level != transaction::isolation_e::READ_COMMITTED)
            m_items.emplace(key, std::make_tuple(action_e::READ, nullptr));
        return {};
    }

    // Case: key exists in the database
    if (m_isolation_level != transaction::isolation_e::READ_COMMITTED)
        m_items.emplace(it_store->first, std::make_tuple(action_e::READ, it_store->second));

    if (add_dependency)
        this->depends_on(key);

    return it_store->second;
}

nplex::stored_value_ptr nplex::transaction_impl::read_or(const char *key, std::string_view default_data, bool check)
{
    auto value = read(key, check);

    if (value == nullptr)
        return gto::make_counted<const stored_value_t>(gto::cstring(default_data), nullptr);

    return value;
}

void nplex::transaction_impl::upsert(const char *key, std::string_view data)
{
    upsert_internal(key, data, true);
}

bool nplex::transaction_impl::upsert_if_changed(const char *key, std::string_view data)
{
    return upsert_internal(key, data, false);
}

bool nplex::transaction_impl::upsert_internal(const char *key, std::string_view data, bool force)
{
    if (!is_valid_key(key) || data.empty())
        throw std::invalid_argument("Invalid key or invalid data");

    if (m_read_only)
        throw nplex_exception("Transaction is read-only");

    auto value = gto::make_counted<const stored_value_t>(
        gto::cstring{data.data(), data.size()}, 
        meta_ptr{}  // Metadata is empty because the current transaction was not committed
    );

    if (m_state != state_e::OPEN)
        throw nplex_exception("Transaction is not open");

    std::lock_guard<decltype(m_mutex_items)> lock_items(m_mutex_items);

    // Search for the key in the transaction
    auto it_tx = m_items.find(key);

    // Case: key was previously read, upserted or deleted in this transaction
    if (it_tx != m_items.end())
    {
        if (m_user && !m_user->is_authorized(CRUD_UPDATE, it_tx->first))
            throw nplex_exception("not authorized to update key {}", it_tx->first.view());

        if (std::get<action_e>(it_tx->second) == action_e::SNAPSHOT)
            m_dirty = true;

        // Case: Same value and not force
        if (!force && 
            std::get<action_e>(it_tx->second) != action_e::DELETE && 
            std::get<stored_value_ptr>(it_tx->second) &&
            std::get<stored_value_ptr>(it_tx->second)->value() == value->value())
            return false;

        // Case: distinct value (or force mode)
        std::get<action_e>(it_tx->second) = action_e::UPSERT;
        std::get<stored_value_ptr>(it_tx->second) = value;
        return true;
    }

    std::lock_guard<decltype(m_store->m_mutex)> lock_store(m_store->m_mutex);

    // Search for the key in the database
    auto it_store = m_store->m_data.find(key);

    // Case: key does not exist in the database
    if (it_store == m_store->m_data.end())
    {
        if (m_user && !m_user->is_authorized(CRUD_CREATE, key))
            throw nplex_exception("not authorized to create key {}", key);

        m_items.emplace(key, std::make_tuple(action_e::UPSERT, value));
        return true;
    }

    if (m_user && !m_user->is_authorized(CRUD_UPDATE, key))
        throw nplex_exception("not authorized to update key {}", key);

    // Case: key exists in database AND has the same value
    if (!force && it_store->second->value() == value->value())
    {
        if (m_isolation_level == transaction::isolation_e::REPEATABLE_READ)
            m_items.emplace(it_store->first, std::make_tuple(action_e::READ, it_store->second));

        return false;
    }

    // Case: key exists in the database with distinct value (or force mode)
    m_items.emplace(it_store->first, std::make_tuple(action_e::UPSERT, value));

    return true;
}

bool nplex::transaction_impl::remove(const key_t &key)
{
    if (!is_valid_key(key))
        throw std::invalid_argument("Invalid key");

    if (m_read_only)
        throw nplex_exception("Transaction is read-only");

    if (m_state != state_e::OPEN)
        throw nplex_exception("Transaction is not open");

    if (m_user && !m_user->is_authorized(CRUD_DELETE, key))
        throw nplex_exception("not authorized to delete key {}", key.view());

    std::lock_guard<decltype(m_mutex_items)> lock_items(m_mutex_items);

    // Search for the key in the transaction
    auto it_tx = m_items.find(key);

    // Case: key was previously read/snapshot, upserted or deleted in this transaction
    if (it_tx != m_items.end())
    {
        // Case: Previously read/snapshot and not found
        if ((std::get<action_e>(it_tx->second) == action_e::READ ||
             std::get<action_e>(it_tx->second) == action_e::SNAPSHOT) && 
            std::get<stored_value_ptr>(it_tx->second) == nullptr)
            return false;

        // Case: Previously removed
        if (std::get<action_e>(it_tx->second) == action_e::DELETE)
            return false;

        // Case: Previously read or upserted
        std::get<action_e>(it_tx->second) = action_e::DELETE;
        std::get<stored_value_ptr>(it_tx->second) = nullptr;
        return true;
    }

    std::lock_guard<decltype(m_store->m_mutex)> lock_store(m_store->m_mutex);

    // Search for the key in the database
    auto it_store = m_store->m_data.find(key);

    // Case: key does not exist in the database
    if (it_store == m_store->m_data.end())
        return false;

    // Case: key exists in the database
    m_items.emplace(it_store->first, std::make_tuple(action_e::DELETE, nullptr));
    return true;
}

std::size_t nplex::transaction_impl::remove(const char *pattern)
{
    if (m_read_only)
        throw nplex_exception("Transaction is read-only");

    if (m_state != state_e::OPEN)
        throw nplex_exception("Transaction is not open");

    std::lock_guard<decltype(m_mutex_items)> lock_items(m_mutex_items);
    std::lock_guard<decltype(m_store->m_mutex)> lock_store(m_store->m_mutex);

    auto ret = for_each(pattern, [this](const key_t &key, [[maybe_unused]] const stored_value_t &value) {
        remove(key);
        return true;
    });

    return ret;
}

bool nplex::transaction_impl::depends_on(const char *pattern)
{
    if (!pattern)
        return false;

    if (m_state != state_e::OPEN)
        throw nplex_exception("Transaction is not open");

    std::lock_guard<decltype(m_mutex_items)> lock_items(m_mutex_items);

    if (!m_depends.contains(pattern))
        m_depends.emplace(pattern);

    return true;
}

std::size_t nplex::transaction_impl::for_each(const char *pattern, const callback_t &callback)
{
    if (!callback || !pattern || *pattern == '\0')
        return 0;

    if (m_state != state_e::OPEN)
        throw nplex_exception("Transaction is not open");

    // We need to store the results in a vector because the callback can 
    // modify the transaction (eg. upsert or delete), and this can 
    // invalidate the iterators.

    std::lock_guard<decltype(m_mutex_items)> lock_items(m_mutex_items);
    std::lock_guard<decltype(m_store->m_mutex)> lock_store(m_store->m_mutex);

    auto kvs = for_each_internal(pattern);
    std::size_t ret = 0;

    for (const auto &kv : kvs)
        if (ret++, !callback(kv.first, *kv.second))
            break;

    return ret;
}

/**
 * Internal method.
 * State is not checked and it is not guarded with a mutex.
 */
std::vector<std::pair<nplex::key_t, nplex::stored_value_ptr>> nplex::transaction_impl::for_each_internal(const char *pattern)
{
    if (!pattern || *pattern == '\0')
        pattern = "**";

    std::vector<std::pair<key_t, stored_value_ptr>> ret;
    std::vector<std::pair<key_t, stored_value_ptr>> pinned;
    std::string_view prefix = std::string_view{pattern, strcspn(pattern, "*?")};
    auto it_tx = (prefix.empty() ? m_items.begin() : m_items.lower_bound(prefix));
    auto it_tx_end = m_items.end();
    auto it_store = (prefix.empty() ? m_store->m_data.begin() : m_store->m_data.lower_bound(prefix));
    auto it_store_end = m_store->m_data.end();

    while (it_tx != it_tx_end || it_store != it_store_end)
    {
        // Move iterators to the next matching key
        while (it_tx != it_tx_end)
        {
            if (!it_tx->first.starts_with(prefix))
                it_tx = it_tx_end;
            else if (glob_match(it_tx->first.data(), pattern))
                break;
            else
                it_tx++;
        }

        // Move iterators to the next matching key
        while (it_store != it_store_end)
        {
            if (!it_store->first.starts_with(prefix))
                it_store = it_store_end;
            else if (glob_match(it_store->first.data(), pattern))
                break;
            else
                it_store++;
        }

        if (it_tx != it_tx_end && it_store != it_store_end)
        {
            if (it_tx->first < it_store->first) // key in transaction
            {
                if (std::get<action_e>(it_tx->second) != action_e::DELETE && std::get<stored_value_ptr>(it_tx->second))
                    ret.emplace_back(it_tx->first, std::get<stored_value_ptr>(it_tx->second));

                if (std::get<action_e>(it_tx->second) == action_e::SNAPSHOT) {
                    std::get<action_e>(it_tx->second) = action_e::READ;
                    m_dirty = true;
                }

                it_tx++;
            }
            else if (it_tx->first > it_store->first)  // key only in store
            {
                ret.emplace_back(it_store->first, it_store->second);

                if (m_isolation_level != transaction::isolation_e::READ_COMMITTED)
                    pinned.emplace_back(it_store->first, it_store->second);

                it_store++;
            }
            else  // key in both places
            {
                if (std::get<action_e>(it_tx->second) != action_e::DELETE && std::get<stored_value_ptr>(it_tx->second))
                    ret.emplace_back(it_tx->first, std::get<stored_value_ptr>(it_tx->second));

                if (std::get<action_e>(it_tx->second) == action_e::SNAPSHOT) {
                    std::get<action_e>(it_tx->second) = action_e::READ;
                    m_dirty = true;
                }

                it_tx++;
                it_store++;
            }
        }
        else if (it_tx != it_tx_end)  // key only in transaction
        {
            if (std::get<action_e>(it_tx->second) != action_e::DELETE && std::get<stored_value_ptr>(it_tx->second))
                ret.emplace_back(it_tx->first, std::get<stored_value_ptr>(it_tx->second));

            if (std::get<action_e>(it_tx->second) == action_e::SNAPSHOT) {
                std::get<action_e>(it_tx->second) = action_e::READ;
                m_dirty = true;
            }

            it_tx++;
        }
        else if (it_store != it_store_end)  // key only in store
        {
            ret.emplace_back(it_store->first, it_store->second);

            if (m_isolation_level != transaction::isolation_e::READ_COMMITTED)
                pinned.emplace_back(it_store->first, it_store->second);

            it_store++;
        }
    }

    // for repeatable read and serializable isolation levels
    // mark pinned values as read in the transaction
    for (const auto &[key, value] : pinned)
        m_items.emplace(key, std::make_tuple(action_e::READ, value));

    return ret;
}

void nplex::transaction_impl::update(const std::vector<change_t> &changes)
{
    if (m_state != state_e::OPEN)
        return;

    log_debug("Updating transaction {}", m_id);

    std::lock_guard<decltype(m_mutex_items)> lock_items(m_mutex_items);

    switch (m_isolation_level)
    {
        case isolation_e::SERIALIZABLE:
            update_serializable(changes);
            break;
        case isolation_e::READ_COMMITTED:
        case isolation_e::REPEATABLE_READ:
            update_default(changes);
            break;
    }

    if (m_dirty || m_depends.empty())
        return;

    // Checking validations
    for (const auto &change : changes)
    {
        for (const auto &depend : m_depends)
        {
            if (!glob_match(change.key.data(), depend.data()))
                continue;

            m_dirty = true;
            break;
        }
    }
}

void nplex::transaction_impl::update_default(const std::vector<change_t> &changes)
{
    if (m_dirty)
        return;

    for (const auto &change : changes)
    {
        auto it_tx = m_items.find(change.key);

        // Case: key does not exist in the transaction
        if (it_tx == m_items.end())
            continue;

        // Case: key exists in the transaction
        m_dirty = true;
        break;
    }
}

void nplex::transaction_impl::update_serializable(const std::vector<change_t> &changes)
{
    for (const auto &change : changes)
    {
        auto it_tx = m_items.find(change.key);

        // Case: key does not exist in the transaction
        if (it_tx == m_items.end())
        {
            switch (change.action)
            {
                case change_t::action_e::CREATE:
                    m_items.emplace(change.key, std::make_tuple(action_e::SNAPSHOT, nullptr));
                    break;
                case change_t::action_e::UPDATE:
                case change_t::action_e::DELETE:
                    m_items.emplace(change.key, std::make_tuple(action_e::SNAPSHOT, change.old_value));
                    break;
            }

            continue;
        }

        // Case: key exists in the transaction
        m_dirty = true;
    }
}

std::future<nplex::transaction::submit_e> nplex::transaction_impl::submit(bool force)
{
    if (m_state != state_e::OPEN)
        throw nplex_exception("Transaction is not open");

    std::lock_guard<decltype(m_mutex_items)> lock_items(m_mutex_items);
    std::lock_guard<decltype(m_mutex_promise)> lock_promise(m_mutex_promise);

    if (m_read_only) {
        m_promise.set_value(submit_e::NO_MODIFICATIONS);
        set_state(state_e::DISCARDED);
        return m_promise.get_future();
    }

    if (!force)
    {
        bool has_modifications = false;

        for (const auto &[key, entry] : m_items) {
            if (std::get<action_e>(entry) != action_e::READ && 
                std::get<action_e>(entry) != action_e::SNAPSHOT) {
                has_modifications = true;
                break;
            }
        }

        if (!has_modifications) {
            m_promise.set_value(submit_e::NO_MODIFICATIONS);
            set_state(state_e::DISCARDED);
            return m_promise.get_future();
        }

        if (m_dirty) {
            m_promise.set_value(submit_e::REJECTED_INTEGRITY);
            set_state(state_e::REJECTED);
            return m_promise.get_future();
        }
    }

    if (auto client = m_client.lock())
    {
        if (force && m_user && !m_user->can_force) {
            m_promise.set_value(submit_e::REJECTED_PERMISSION);
            set_state(state_e::REJECTED);
            return m_promise.get_future();
        }

        set_state(state_e::SUBMITTED);
        client->push_command(std::make_unique<submit_req_t>(shared_from_this(), force));
        return m_promise.get_future();
    }

    throw nplex_exception("Client is no longer available");
}

void nplex::transaction_impl::set_submit_result(std::exception_ptr eptr)
{
    std::lock_guard<decltype(m_mutex_promise)> lock_promise(m_mutex_promise);

    if (m_state != state_e::SUBMITTED)
        return;

    try {
        if (eptr)
            std::rethrow_exception(eptr);
    }
    catch (const std::exception &e) {
        log_debug("Tx {} submit error: {}", m_id, e.what());
    }
    catch (...) {
        log_debug("Tx {} submit error: unknown exception", m_id);
    }

    set_state(state_e::ABORTED);
    m_promise.set_exception(eptr);
}

void nplex::transaction_impl::set_submit_result(msgs::SubmitCode code)
{
    std::lock_guard<decltype(m_mutex_promise)> lock_promise(m_mutex_promise);

    if (m_state != state_e::SUBMITTED)
        return;

    log_debug("Tx {} submit result: {}", m_id, msgs::EnumNameSubmitCode(code));

    switch (code)
    {
        case msgs::SubmitCode::ACCEPTED:
            set_state(state_e::ACCEPTED);
            break;
        case msgs::SubmitCode::TRY_LATER:
            set_state(state_e::OPEN);
            m_promise.set_value(submit_e::TRY_LATER);
            m_promise = std::promise<submit_e>{};
            break;
        case msgs::SubmitCode::NO_MODIFICATIONS:
            set_state(state_e::DISCARDED);
            m_promise.set_value(submit_e::NO_MODIFICATIONS);
            break;
        case msgs::SubmitCode::REJECTED_PERMISSION:
            set_state(state_e::REJECTED);
            m_promise.set_value(submit_e::REJECTED_PERMISSION);
            break;
        case msgs::SubmitCode::REJECTED_OLD_REVISION:
            set_state(state_e::REJECTED);
            m_promise.set_value(submit_e::REJECTED_OLD_REVISION);
            break;
        case msgs::SubmitCode::REJECTED_INTEGRITY:
            set_state(state_e::REJECTED);
            m_promise.set_value(submit_e::REJECTED_INTEGRITY);
            break;
        case msgs::SubmitCode::REJECTED_DEPENDENCY:
            set_state(state_e::REJECTED);
            m_promise.set_value(submit_e::REJECTED_DEPENDENCY);
            break;
        default:
            set_state(state_e::REJECTED);
            m_promise.set_value(submit_e::REJECTED_OTHER);
            break;
    }
}

void nplex::transaction_impl::confirm_commit([[maybe_unused]] rev_t rev)
{
    std::lock_guard<decltype(m_mutex_promise)> lock_promise(m_mutex_promise);

    if (m_state != state_e::ACCEPTED)
        return;

    set_state(state_e::COMMITTED);
    m_promise.set_value(submit_e::COMMITTED);
}
