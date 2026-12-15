#include "nplex-cpp/exception.hpp"
#include "store.hpp"
#include "schema.hpp"
#include "utils.hpp"
#include <cassert>
#include <chrono>

namespace {

using namespace nplex;

gto::cstring create_cstring(const flatbuffers::Vector<std::uint8_t> *value) {
    return gto::cstring{reinterpret_cast<const char *>(value->data()), static_cast<std::size_t>(value->size())};
}

}; // unnamed namespace

nplex::rev_t nplex::store_t::rev() const
{
    std::lock_guard<decltype(m_mutex)> lock(m_mutex);
    return m_rev;
}

nplex::username_t nplex::store_t::get_unified_username(std::string_view username)
{
    auto it = m_usernames.find(username);

    if (it == m_usernames.end())
    {
        username_t unified_username{username};
        m_usernames.emplace(unified_username);
        return unified_username;
    }
    else
    {
        return *it;
    }
}

nplex::meta_ptr nplex::store_t::create_meta(const msgs::Update *updmsg)
{
    rev_t rev_ = updmsg->rev();
    std::string_view username = updmsg->username()->c_str();
    millis_t timestamp = std::chrono::milliseconds{updmsg->timestamp()};
    std::uint32_t tx_type = updmsg->tx_type();

    return gto::make_counted<const meta_t>(
                    meta_t{rev_, get_unified_username(username), timestamp, tx_type}
                );
}

nplex::change_t nplex::store_t::upsert_entry(const char *key, const stored_value_ptr &value)
{
    assert(value && value->meta());

    if (!is_valid_key(key))
        throw nplex_exception("Trying to upsert an invalid key: {}", key);

    change_t change = {change_t::action_e::UPDATE, nullptr, nullptr, nullptr};
    auto it = m_data.find(key);

    if (it != m_data.end())
    {
        change.action = change_t::action_e::UPDATE;
        change.key = it->first;
        change.new_value = value;
        change.old_value = it->second;

        it->second = value;
    }
    else
    {
        nplex::key_t ckey = key;

        change.action = change_t::action_e::CREATE;
        change.key = ckey;
        change.new_value = value;
        change.old_value = nullptr;

        m_data[ckey] = value;
    }

    return change;
}

nplex::change_t nplex::store_t::delete_entry(const char *key)
{
    if (!is_valid_key(key))
        throw nplex_exception("Trying to delete an invalid key: {}", key);

    change_t change = {change_t::action_e::DELETE, nullptr, nullptr, nullptr};
    auto it = m_data.find(key);

    if (it == m_data.end())
        return change;

    change.key = it->first;
    change.new_value = nullptr;
    change.old_value = it->second;

    m_data.erase(it);

    return change;
}

void nplex::store_t::load(const msgs::Snapshot *snapshot)
{
    std::lock_guard<decltype(m_mutex)> lock(m_mutex);

    m_rev = 0;
    m_data.clear();
    m_usernames.clear();

    if (!snapshot)
        return;

    auto updates = snapshot->updates();

    if (updates)
    {
        for (flatbuffers::uoffset_t i = 0; i < updates->size(); i++)
        {
            auto updmsg = updates->Get(i);

            if (!updmsg || updmsg->rev() > snapshot->rev())
                throw nplex_exception("Snapshot at r{} contains entries at r{}", snapshot->rev(), m_rev);

            update_internal(updmsg);
        }
    }

    m_rev = snapshot->rev();
}

std::pair<std::vector<change_t>, nplex::meta_ptr> nplex::store_t::update(const msgs::Update *updmsg)
{
    std::lock_guard<decltype(m_mutex)> lock(m_mutex);
    return update_internal(updmsg);
}

std::pair<std::vector<change_t>, nplex::meta_ptr> nplex::store_t::update_internal(const msgs::Update *updmsg)
{
    if (!updmsg) {
        assert(false);
        return {};
    }

    std::vector<change_t> changes;
    auto upserts = updmsg->upserts();
    auto deletes = updmsg->deletes();

    changes.reserve((upserts ? upserts->size() : 0) + (deletes ? deletes->size() : 0));

    rev_t rev = updmsg->rev();

    if (rev <= m_rev)
        throw nplex_exception("Received an update to r{} when store is at r{}", rev, m_rev);

    auto meta = create_meta(updmsg);

    m_rev = rev;

    if (upserts)
    {
        for (flatbuffers::uoffset_t i = 0; i < upserts->size(); i++)
        {
            auto keyval = upserts->Get(i);

            if (!keyval || !keyval->key() || !keyval->value())
                throw nplex_exception("Malformed update message at r{}", rev);

            auto key = keyval->key()->c_str();
            gto::cstring data = create_cstring(keyval->value());
            auto value = gto::make_counted<const stored_value_t>(data, meta);

            auto change = upsert_entry(key, value);

            if (!change.key.empty())
                changes.push_back(change);
        }
    }

    if (deletes)
    {
        for (flatbuffers::uoffset_t i = 0; i < deletes->size(); i++)
        {
            auto key = deletes->Get(i);

            if (!key || !key->c_str())
                throw nplex_exception("Malformed update message at r{}", rev);

            auto change = delete_entry(key->c_str());

            if (!change.key.empty())
                changes.push_back(change);
        }
    }

    return {changes, meta};
}
